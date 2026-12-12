//
// RT64
//

#include "rt64_workload_queue.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unordered_set>

#include "common/rt64_stage_timer.h"
#include "common/rt64_thread.h"

#include "rt64_present_queue.h"
#include "hle/rt64_turok2_adon_cover.h"

#define ENABLE_HIGH_RESOLUTION_RENDERER 1

namespace RT64 {
    // WorkloadQueue

    WorkloadQueue::WorkloadQueue() {
        reset();
    }

    WorkloadQueue::~WorkloadQueue() {
        threadsRunning = false;
        cursorCondition.notify_all();
        idleCondition.notify_all();

        if (renderThread != nullptr) {
            renderThread->join();
            delete renderThread;
        }

        if (idleThread != nullptr) {
            idleThread->join();
            delete idleThread;
        }

        workloadIdCondition.notify_all();
    }

    void WorkloadQueue::reset() {
        for (Workload &w : workloads) {
            w.reset();
        }

        threadCursor = 0;
        writeCursor = 0;
        barrierCursor = int(workloads.size()) - 1;
        workloadId = 0;
        lastPresentId = 0;
    }

    void WorkloadQueue::advanceToNextWorkload() {
        int nextWriteCursor = (writeCursor + 1) % workloads.size();

        // Stall the thread until the barrier is lifted if we're trying to write on a workload being used by the GPU.
        // Yield between polls: a tight lock/unlock loop can starve the workload
        // thread that needs cursorMutex to move barrierCursor, which freezes
        // Gfx in fullSync and leaves every game thread in osRecvMesg.
        bool waitForBarrier;
        auto stall_started = std::chrono::steady_clock::now();
        uint32_t stall_reports = 0;
        do {
            {
                const std::scoped_lock lock(cursorMutex);
                waitForBarrier = (nextWriteCursor == barrierCursor);
            }
            if (waitForBarrier) {
                std::this_thread::yield();
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - stall_started).count();
                if (elapsed >= static_cast<long long>((stall_reports + 1) * 2000)) {
                    std::fprintf(stderr,
                        "[rt64] workload barrier stall write=%d next=%d barrier=%d elapsed_ms=%lld\n",
                        writeCursor, nextWriteCursor, barrierCursor,
                        static_cast<long long>(elapsed));
                    stall_reports++;
                }
            }
        } while (waitForBarrier);

        static const bool barrierLog = std::getenv("TUROK2_HITCH_LOG") != nullptr;
        if (barrierLog) {
            static uint64_t barrierReports = 0;
            const double stallMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - stall_started).count();
            if ((stallMs > 2.0) && (barrierReports < 3000)) {
                barrierReports++;
                std::fprintf(stderr, "[hitch:barrier] stall=%.1fms workloads=%zu\n", stallMs, workloads.size());
            }
        }

        // Modify the cursor and notify anything waiting on the queue.
        {
            const std::scoped_lock lock(cursorMutex);
            writeCursor = nextWriteCursor;
        }

        cursorCondition.notify_all();
    }

    void WorkloadQueue::repeatLastWorkload() {
        {
            const std::scoped_lock lock(cursorMutex);
            threadCursor = previousWriteCursor();
        }

        cursorCondition.notify_all();
    }

    uint32_t WorkloadQueue::previousWriteCursor() const {
        if (writeCursor > 0) {
            return writeCursor - 1;
        }
        else {
            return uint32_t(workloads.size()) - 1;
        }
    }

    void WorkloadQueue::waitForIdle() {
        std::unique_lock<std::mutex> threadLock(threadMutex);
    }

    void WorkloadQueue::waitForWorkloadId(uint64_t waitId) {
        std::unique_lock<std::mutex> workloadLock(workloadIdMutex);
        workloadIdCondition.wait(workloadLock, [&]() {
            return (waitId <= workloadId) || !threadsRunning;
        });
    }

    void WorkloadQueue::setup(const External &ext) {
        this->ext = ext;

        rspProcessor = std::make_unique<RSPProcessor>(ext.device);
        vertexProcessor = std::make_unique<VertexProcessor>(ext.device);
        framebufferRenderer = std::make_unique<FramebufferRenderer>(ext.workloadGraphicsWorker, true, ext.createdGraphicsAPI, ext.shaderLibrary);
        renderFramebufferManager = std::make_unique<RenderFramebufferManager>(ext.device);
        queryPool = ext.device->createQueryPool(2);

        projectionProcessor.setup(ext.workloadGraphicsWorker);
        transformProcessor.setup(ext.workloadGraphicsWorker);
        tileProcessor.setup(ext.workloadGraphicsWorker);
        lookAtProcessor.setup(ext.workloadGraphicsWorker);

        threadsRunning = true;
        renderThread = new std::thread(&WorkloadQueue::renderThreadLoop, this);
        idleThread = new std::thread(&WorkloadQueue::idleThreadLoop, this);
    }

    void WorkloadQueue::updateMultisampling() {
        renderFramebufferManager->destroyAll();
        dummyDepthTarget.reset();
        framebufferRenderer->updateMultisampling();
    }

    void WorkloadQueue::threadConfigurationUpdate(hlslpp::uint2 viFbSize, WorkloadConfiguration &workloadConfig) {
        const std::scoped_lock lock(ext.sharedResources->configurationMutex);
        const bool sizeChanged = ext.sharedResources->swapChainSizeChanged;
        ext.sharedResources->swapChainSizeChanged = false;
        
        // Retrieve the reference height to be used for determining the resolution scale. Impose a minimum in case
        // the game is using too small of a portion of the VI.
        const uint32_t MinimumReferenceHeight = 60;
        const uint32_t referenceHeight = (viFbSize[1] > 0) ? std::max(viFbSize[1], MinimumReferenceHeight) : 360;

        // Compute the aspect ratio to be used for the frame.
        workloadConfig.aspectRatioSource = (viFbSize[1] > 0) ? float(viFbSize[0]) / float(viFbSize[1]) : (480.0f / 360.0f);

        const auto ratioMode = ext.sharedResources->userConfig.aspectRatio;
        switch (ratioMode) {
        case UserConfiguration::AspectRatio::Expand:
            if ((ext.sharedResources->swapChainWidth > 0) && (ext.sharedResources->swapChainHeight > 0)) {
                const float derivedRatioTarget = float(ext.sharedResources->swapChainWidth) / float(ext.sharedResources->swapChainHeight);
                workloadConfig.aspectRatioTarget = std::max(derivedRatioTarget, workloadConfig.aspectRatioSource);
            }
            else {
                workloadConfig.aspectRatioTarget = workloadConfig.aspectRatioSource;
            }

            break;
        case UserConfiguration::AspectRatio::Manual:
            workloadConfig.aspectRatioTarget = float(ext.sharedResources->userConfig.aspectTarget);
            break;
        case UserConfiguration::AspectRatio::Original:
        default:
            workloadConfig.aspectRatioTarget = workloadConfig.aspectRatioSource;
            break;
        }

        // Compute the extended GBI aspect ratio percentage to be used for the frame.
        const auto extRatioMode = ext.sharedResources->userConfig.extAspectRatio;
        switch (extRatioMode) {
        case UserConfiguration::AspectRatio::Expand:
            workloadConfig.extAspectPercentage = 1.0f;
            break;
        case UserConfiguration::AspectRatio::Manual:
            if ((ext.sharedResources->swapChainWidth > 0) && (ext.sharedResources->swapChainHeight > 0)) {
                const float reducedExtTarget = float(ext.sharedResources->userConfig.extAspectTarget) - workloadConfig.aspectRatioSource;
                const float reducedDisplayTarget = workloadConfig.aspectRatioTarget - workloadConfig.aspectRatioSource;
                if ((reducedExtTarget > 0.0f) && (reducedDisplayTarget > 0.0f)) {
                    workloadConfig.extAspectPercentage = std::clamp((reducedExtTarget / reducedDisplayTarget), 0.0f, 1.0f);
                }
                else {
                    workloadConfig.extAspectPercentage = 0.0f;
                }
            }
            else {
                workloadConfig.extAspectPercentage = 0.0f;
            }

            break;
        case UserConfiguration::AspectRatio::Original:
        default:
            workloadConfig.extAspectPercentage = 0.0f;
            break;
        }

        // Compute the resolution scaling to be used for the frame.
        float resolutionMultiplier;
        const auto resolutionMode = ext.sharedResources->userConfig.resolution;
        switch (resolutionMode) {
        case UserConfiguration::Resolution::WindowIntegerScale:
            if (ext.sharedResources->swapChainHeight > 0) {
                resolutionMultiplier = std::max(float((ext.sharedResources->swapChainHeight + referenceHeight - 1) / referenceHeight), 1.0f);
            }
            else {
                resolutionMultiplier = 1.0f;
            }

            break;
        case UserConfiguration::Resolution::Manual:
            resolutionMultiplier = float(ext.sharedResources->userConfig.resolutionMultiplier);
            break;
        case UserConfiguration::Resolution::Original:
        default:
            resolutionMultiplier = 1.0f;
            break;
        }

        uint32_t msaaSampleCount = ext.sharedResources->userConfig.msaaSampleCount();

        // Build the resolution scale vector from the configuration.
        workloadConfig.aspectRatioScale = workloadConfig.aspectRatioTarget / workloadConfig.aspectRatioSource;
        workloadConfig.resolutionScale = { resolutionMultiplier * workloadConfig.aspectRatioScale, resolutionMultiplier };
        workloadConfig.downsampleMultiplier = ext.sharedResources->userConfig.downsampleMultiplier;
        ext.sharedResources->resolutionScale = workloadConfig.resolutionScale;

        // Find the target refresh rate from the configuration.
        const auto refreshRate = ext.sharedResources->userConfig.refreshRate;
        switch (refreshRate) {
        case UserConfiguration::RefreshRate::Display:
            workloadConfig.targetRate = ext.sharedResources->swapChainRate;
            break;
        case UserConfiguration::RefreshRate::Manual:
            workloadConfig.targetRate = ext.sharedResources->userConfig.refreshRateTarget;

            // Limit the target rate to the rate detected by the swap chain.
            if ((ext.sharedResources->swapChainRate > 0) && (workloadConfig.targetRate > ext.sharedResources->swapChainRate)) {
                workloadConfig.targetRate = ext.sharedResources->swapChainRate;
            }

            break;
        case UserConfiguration::RefreshRate::Original:
        default:
            workloadConfig.targetRate = 0;
            break;
        }

        // Unique 60 Hz DLs are presented as-is. RT64 frame-matching is the
        // 30/15 interpolated look the port is leaving. Opt back in only with
        // TUROK2_RT64_INTERPOLATE=1 or the authored-cadence A/B switch.
        static const bool interpolate_on = [] {
            const auto env_on = [](const char* name) {
                const char* value = std::getenv(name);
                return value != nullptr && value[0] != '\0' && std::strcmp(value, "0") != 0;
            };
            return env_on("TUROK2_RT64_INTERPOLATE") || env_on("TUROK2_AUTHORED_CADENCE");
        }();
        static const bool interpolate_off =
            [] {
                const char* value = std::getenv("TUROK2_DISABLE_INTERPOLATION");
                return value != nullptr && value[0] != '\0' && std::strcmp(value, "0") != 0;
            }();
        if (!interpolate_on) {
            workloadConfig.targetRate = 0;
        }
        if (interpolate_off) {
            workloadConfig.targetRate = 0;
        }

        // Store the rate that was chosen for the configuration.
        ext.sharedResources->targetRate = workloadConfig.targetRate;

#   if RT_ENABLED
        workloadConfig.raytracingEnabled = rtEnabled;

        if (workloadConfig.raytracingEnabled && (ext.sharedResources->rtConfigChanged || ext.sharedResources->fbConfigChanged || sizeChanged)) {
            // Only load the RT pipeline if the device supports it.
             if (ext.device->getCapabilities().raytracing && !ext.rtShaderCache->isSetup()) {
                 ext.rtShaderCache->setup();
            }

            framebufferRenderer->setRaytracingConfig(ext.sharedResources->rtConfig, ext.sharedResources->fbConfigChanged || sizeChanged);
            ext.sharedResources->rtConfigChanged = false;
        }
#   endif
        
        workloadConfig.postBlendNoise = ext.sharedResources->emulatorConfig.dither.postBlendNoise;
        workloadConfig.postBlendNoiseNegative = ext.sharedResources->emulatorConfig.dither.postBlendNoiseNegative;
        
        if (ext.sharedResources->fbConfigChanged || sizeChanged) {
            {
                // Wait until the other queue has stopped using the interpolated color targets.
                std::unique_lock<std::mutex> interpolatedLock(ext.sharedResources->interpolatedMutex);
                InterpolatedFrameCounters &curFrameCounters = ext.sharedResources->interpolatedFrames[ext.sharedResources->interpolatedFramesIndex];
                ext.sharedResources->interpolatedCondition.wait(interpolatedLock, [&]() {
                    return curFrameCounters.presented >= curFrameCounters.available;
                });
            }

            std::scoped_lock<std::mutex> managerLock(ext.sharedResources->managerMutex);
            FramebufferManager &fbManager = ext.sharedResources->framebufferManager;
            RenderTargetManager &targetManager = ext.sharedResources->renderTargetManager;
            renderFramebufferManager->destroyAll();
            targetManager.destroyAll();
            fbManager.destroyAllTileCopies();
            ext.sharedResources->fbConfigChanged = false;
            ext.sharedResources->interpolatedColorTargets.clear();
        }

        if (ext.sharedResources->userConfigChanged) {
            idleMutex.lock();
            idleActive = ext.sharedResources->userConfig.idleWorkActive;
            idleMutex.unlock();
            idleCondition.notify_all();
        }
    }

    void WorkloadQueue::threadConfigurationValidate() {
        const std::scoped_lock lock(ext.sharedResources->configurationMutex);
        if (ext.sharedResources->userConfigChanged) {
            ext.sharedResources->newConfigValidated = true;
            ext.sharedResources->userConfigChanged = false;
        }
    }
    
    void WorkloadQueue::threadRenderFrame(GameFrame &curFrame, const GameFrame &prevFrame, const WorkloadConfiguration &workloadConfig,
        const DebuggerRenderer &debuggerRenderer, const DebuggerCamera &debuggerCamera, float curFrameWeight, float prevFrameWeight,
        float deltaTimeMs, RenderTargetKey overrideTargetKey, int32_t overrideTargetFbPairIndex, RenderTarget *overrideTarget,
        uint32_t overrideTargetModifier, bool uploadVelocity, bool uploadExtras, bool interpolateTiles, bool interpolateLookAts)
    {
#   if ENABLE_HIGH_RESOLUTION_RENDERER
        static const bool hitchLog = std::getenv("TUROK2_HITCH_LOG") != nullptr;
        using HitchClock = std::chrono::steady_clock;
        const HitchClock::time_point lockStart = HitchClock::now();
        std::scoped_lock<std::mutex> managerLock(ext.sharedResources->workloadMutex);
        const HitchClock::time_point frameStart = HitchClock::now();
        double gpuMs = 0.0;
        double submitWaitMs = 0.0;
        FramebufferManager &fbManager = ext.sharedResources->framebufferManager;
        RenderTargetManager &targetManager = ext.sharedResources->renderTargetManager;
        const bool usingMSAA = (targetManager.multisampling.sampleCount > 1);

        rendererCPUProfiler.start();

        const bool aspectRatioAdjustment = (abs(workloadConfig.aspectRatioScale - 1.0f) > 1e-6f);
        const bool processProjections = aspectRatioAdjustment || prevFrame.matched|| curFrame.isDebuggerCameraEnabled(*this);
        bool uploadProjections = false;
        if (processProjections) {
            ProjectionProcessor::ProcessParams projParams;
            projParams.worker = ext.workloadGraphicsWorker;
            projParams.workloadQueue = this;
            projParams.curFrame = &curFrame;
            projParams.prevFrame = &prevFrame;
            projParams.curFrameWeight = curFrameWeight;
            projParams.prevFrameWeight = prevFrameWeight;
            projParams.aspectRatioScale = workloadConfig.aspectRatioScale;
            projectionProcessor.process(projParams);
            projectionProcessor.upload(projParams);
            uploadProjections = true;
        }

        const bool processTransforms = prevFrame.matched;
        bool uploadTransforms = false;
        if (processTransforms) {
            TransformProcessor::ProcessParams transformParams;
            transformParams.worker = ext.workloadGraphicsWorker;
            transformParams.workloadQueue = this;
            transformParams.curFrame = &curFrame;
            transformParams.prevFrame = &prevFrame;
            transformParams.curFrameWeight = curFrameWeight;
            transformParams.prevFrameWeight = prevFrameWeight;
            transformProcessor.process(transformParams);
            transformProcessor.upload(transformParams);
            uploadTransforms = true;
        }

        bool uploadTiles = false;
        if (interpolateTiles) {
            TileProcessor::ProcessParams tileParams;
            tileParams.worker = ext.workloadGraphicsWorker;
            tileParams.workloadQueue = this;
            tileParams.curFrame = &curFrame;
            tileParams.prevFrame = &prevFrame;
            tileParams.curFrameWeight = curFrameWeight;
            tileParams.prevFrameWeight = prevFrameWeight;
            tileProcessor.process(tileParams);
            tileProcessor.upload(tileParams);
            uploadTiles = true;
        }

        bool uploadLookAts = false;
        if (interpolateLookAts) {
            LookAtProcessor::ProcessParams lookAtParams;
            lookAtParams.worker = ext.workloadGraphicsWorker;
            lookAtParams.workloadQueue = this;
            lookAtParams.curFrame = &curFrame;
            lookAtParams.prevFrame = &prevFrame;
            lookAtParams.curFrameWeight = curFrameWeight;
            lookAtParams.prevFrameWeight = prevFrameWeight;
            lookAtProcessor.process(lookAtParams);
            lookAtProcessor.upload(lookAtParams);
            uploadLookAts = true;
        }

        // Reset the max height tracking for all active framebuffers.
        fbManager.resetTracking();

        if ((overrideTarget != nullptr) && !usingMSAA) {
            targetManager.setOverride(overrideTargetKey, overrideTarget);
        }

        for (uint32_t w = 0; w < curFrame.workloads.size(); w++) {
            Workload &workload = workloads[curFrame.workloads[w]];

            // There's no guarantee the RSP was processed if framebuffers were not rendered.
            const bool processRSP = true;
            if (processRSP) {
                workload.resetRSPOutputBuffers();

                RSPProcessor::ProcessParams rspParams;
                rspParams.worker = ext.workloadGraphicsWorker;
                rspParams.drawData = &workload.drawData;
                rspParams.drawBuffers = &workload.drawBuffers;
                rspParams.outputBuffers = &workload.outputBuffers;
                rspParams.prevFrameWeight = prevFrameWeight;
                rspParams.curFrameWeight = curFrameWeight;
                rspProcessor->process(rspParams);
            }

            const bool processWorldVertices = prevFrame.matched;
            if (processWorldVertices) {
                workload.resetWorldOutputBuffers();

                VertexProcessor::ProcessParams vertexParams;
                vertexParams.worker = ext.workloadGraphicsWorker;
                vertexParams.drawData = &workload.drawData;
                vertexParams.drawBuffers = &workload.drawBuffers;
                vertexParams.outputBuffers = &workload.outputBuffers;
                vertexParams.curFrameWeight = curFrameWeight;
                vertexParams.prevFrameWeight = prevFrameWeight;
                vertexProcessor->process(vertexParams);
            }

            hlslpp::float2 fixedResScale;
            Framebuffer *colorFb;
            Framebuffer *depthFb;
            uint32_t nativeColorWidth;
            uint32_t nativeColorHeight;
            uint32_t targetWidth;
            uint32_t targetHeight;
            uint32_t targetMisalignX;
            uint32_t rtWidth;
            uint32_t rtHeight;
            RenderTarget *colorTarget;
            RenderTarget *depthTarget;
            RenderFramebufferKey fbKey;
            auto getTargetsFromPair = [&](uint32_t f) {
                const FramebufferPair &fbPair = workload.fbPairs[f];
                const auto &colorImg = fbPair.colorImage;
                const auto &depthImg = fbPair.depthImage;
                fixedResScale = workloadConfig.resolutionScale;
                if (!fbPair.drawColorRect.isEmpty()) {
                    colorFb = nullptr;
                    depthFb = nullptr;
                    nativeColorWidth = colorImg.width;
                    nativeColorHeight = fbPair.drawColorRect.bottom(true);

                    // When the target is much bigger than the reference height, we reduce the resolution scaling (but clamped to 1.0).
                    const uint32_t heightThreshold = (workload.viFbSize[1] > 0) ? ((workload.viFbSize[1] * 3) / 2) : 540;
                    uint32_t downsampleMultiplier = workloadConfig.downsampleMultiplier;
                    if ((nativeColorHeight >= heightThreshold) && (fixedResScale[1] >= 2.0f)) {
                        fixedResScale = hlslpp::max(fixedResScale / 2.0f, hlslpp::float2(1.0f, 1.0f));
                        downsampleMultiplier = std::max(downsampleMultiplier / 2U, 1U);
                    }

                    if (fbPair.depthRead || fbPair.depthWrite || fbPair.fastPaths.clearDepthOnly) {
                        uint32_t depthAddress = fbPair.fastPaths.clearDepthOnly ? colorImg.address : depthImg.address;
                        depthFb = &fbManager.get(depthAddress, G_IM_SIZ_16b, nativeColorWidth, nativeColorHeight);
                        depthFb->everUsedAsDepth = true;
                    }
                    else {
                        depthFb = nullptr;
                    }

                    // Ensure dimensions are the same for the color and depth targets based on their previous sizes.
                    fbKey = RenderFramebufferKey();

                    if (!fbPair.fastPaths.clearDepthOnly) {
                        colorFb = &fbManager.get(colorImg.address, colorImg.siz, nativeColorWidth, nativeColorHeight);
                    }

                    if (colorFb != nullptr) {
                        fbKey.colorTargetKey = RenderTargetKey(colorFb->addressStart, colorFb->width, colorFb->siz, Framebuffer::Type::Color);
                        colorTarget = &targetManager.get(fbKey.colorTargetKey);
                    }
                    else {
                        colorTarget = nullptr;
                    }

                    // Apply the modifier key if we retrieved the override target.
                    if ((colorTarget != nullptr) && (colorTarget == overrideTarget)) {
                        fbKey.modifierKey = overrideTargetModifier;
                    }

                    fixedResScale = RenderTarget::computeFixedResolutionScale(colorImg.width, fixedResScale);
                    RenderTarget::computeScaledSize(nativeColorWidth, nativeColorHeight, fixedResScale, targetWidth, targetHeight, targetMisalignX);

                    rtWidth = targetWidth;
                    rtHeight = targetHeight;

                    // The desired size should not be less than the existing size of the color and depth targets.
                    RenderTarget *chosenRt = nullptr;
                    if (depthFb != nullptr) {
                        fbKey.depthTargetKey = RenderTargetKey(depthFb->addressStart, depthFb->width, depthFb->siz, Framebuffer::Type::Depth);
                        depthTarget = &targetManager.get(fbKey.depthTargetKey);
                        depthTarget->resolutionScale = fixedResScale;
                        rtWidth = std::max(rtWidth, depthTarget->width);
                        rtHeight = std::max(rtHeight, depthTarget->height);
                        chosenRt = depthTarget;
                    }
                    else {
                        depthTarget = nullptr;
                    }

                    if (colorTarget != nullptr) {
                        rtWidth = std::max(rtWidth, colorTarget->width);
                        rtHeight = std::max(rtHeight, colorTarget->height);
                        chosenRt = colorTarget;
                    }

                    assert(chosenRt != nullptr);
                    chosenRt->resolutionScale = fixedResScale;
                    chosenRt->downsampleMultiplier = downsampleMultiplier;
                    chosenRt->misalignX = targetMisalignX;
                    chosenRt->invMisalignX = (targetMisalignX > 0) ? (std::lround(fixedResScale.y) - targetMisalignX) : 0;

                    assert((colorTarget != nullptr) || (depthTarget != nullptr));
                    return true;
                }
                else {
                    return false;
                }
            };

            thread_local std::unordered_set<RenderTarget *> resizedTargets;
            thread_local std::vector<std::pair<RenderTarget *, RenderTarget *>> colorDepthPairs;
            resizedTargets.clear();
            colorDepthPairs.clear();

            const uint32_t fbPairCount = (debuggerRenderer.framebufferIndex >= 0) ? (debuggerRenderer.framebufferIndex + 1) : workload.fbPairCount;
            for (uint32_t f = 0; f < fbPairCount; f++) {
                const FramebufferPair &fbPair = workload.fbPairs[f];
#           if RT_ENABLED
                for (uint32_t p = 0; p < fbPair.projectionCount; p++) {
                    const Projection &proj = fbPair.projections[p];
                    const bool perspProj = (proj.type == Projection::Type::Perspective);
                    const bool rtProj = (perspProj && workloadConfig.raytracingEnabled && fbPair.depthWrite); // TODO: Move this condition out of here, ideally by moving the shader submission elsewhere.
                    if (!rtProj) {
                        continue;
                    }

                    // Submit RT shaders if it's an RT proj.
                    for (uint32_t d = 0; d < proj.gameCallCount; d++) {
                        const GameCall &call = proj.gameCalls[d];
                        ext.rtShaderCache->submit(call.shaderDesc);
                    }
                }
#           endif

                // Resize the render targets for this framebuffer pair if necessary.
                if (getTargetsFromPair(f)) {
                    // Resize the native target buffers.
                    if (colorFb != nullptr) {
                        colorFb->nativeTarget.resetBufferHistory();
                    }

                    if (depthFb != nullptr) {
                        depthFb->nativeTarget.resetBufferHistory();
                    }

                    if ((colorTarget != nullptr) && colorTarget->resize(ext.workloadGraphicsWorker, rtWidth, rtHeight)) {
                        resizedTargets.emplace(colorTarget);
                        colorFb->readHeight = 0;
                    }

                    // Set up the dummy target used for rendering the depth if no depth framebuffer is active.
                    if (depthFb == nullptr) {
                        if (dummyDepthTarget == nullptr) {
                            dummyDepthTarget = std::make_unique<RenderTarget>(0, Framebuffer::Type::Depth, targetManager.multisampling, targetManager.usesHDR);
                            dummyDepthTarget->setupDepth(ext.workloadGraphicsWorker, rtWidth, rtHeight);
                        }

                        if ((dummyDepthTarget != nullptr) && dummyDepthTarget->resize(ext.workloadGraphicsWorker, rtWidth, rtHeight)) {
                            resizedTargets.emplace(dummyDepthTarget.get());
                        }

                        if (colorTarget != nullptr) {
                            colorDepthPairs.emplace_back(colorTarget, dummyDepthTarget.get());
                        }
                    }
                    else if (depthTarget != nullptr) {
                        if (colorTarget != nullptr) {
                            colorDepthPairs.emplace_back(colorTarget, depthTarget);
                        }

                        if (depthTarget->resize(ext.workloadGraphicsWorker, rtWidth, rtHeight)) {
                            resizedTargets.emplace(depthTarget);
                            depthFb->readHeight = 0;
                        }
                    }
                }

                fbManager.setupOperations(ext.workloadGraphicsWorker, fbPair.startFbOperations, fixedResScale, targetManager, &resizedTargets);
                fbManager.setupOperations(ext.workloadGraphicsWorker, fbPair.endFbOperations, fixedResScale, targetManager, &resizedTargets);
            }

            // Make sure all depth targets are at least bigger than their corresponding color targets.
            for (auto colorDepthPair : colorDepthPairs) {
                if (colorDepthPair.second->resize(ext.workloadGraphicsWorker, colorDepthPair.first->width, colorDepthPair.first->height)) {
                    resizedTargets.emplace(colorDepthPair.second);
                }
            }

            for (RenderTarget *renderTarget : resizedTargets) {
                renderFramebufferManager->destroyAllWithRenderTarget(renderTarget);
            }

            uint32_t gameCallCursor = 0;
            const uint32_t gameCallCountMax = (debuggerRenderer.globalDrawCallIndex >= 0) ? (debuggerRenderer.globalDrawCallIndex + 1) : workload.gameCallCount;
            thread_local std::vector<BufferUploader *> bufferUploaders;
            bufferUploaders.clear();

            // Indicate to the texture cache the textures must not be deleted.
            ext.textureCache->incrementLock();

            // Reset the texture cache vectors for the framebuffer renderer.
            framebufferRenderer->updateTextureCache(ext.textureCache);

            for (uint32_t f = 0; f < fbPairCount; f++) {
                const FramebufferPair &fbPair = workload.fbPairs[f];
                fbManager.performDiscards(fbPair.startFbDiscards);
            }
            
            // Add all framebuffer pairs to the framebuffer renderer and setup the operations.
            scratchFbChangePool.reset();
            fbManager.resetOperations();
            framebufferRenderer->resetFramebuffers(ext.workloadGraphicsWorker, ubershadersVisible, workload.extended.ditherNoiseStrength, targetManager.multisampling);

#       if RT_ENABLED
            if (workloadConfig.raytracingEnabled) {
                framebufferRenderer->resetRaytracing(ext.rtShaderCache, ext.blueNoiseTexture);
            }
#       endif

            for (uint32_t f = 0; f < fbPairCount; f++) {
                const FramebufferPair &fbPair = workload.fbPairs[f];
                if (getTargetsFromPair(f)) {
                    RenderFramebufferStorage &fbStorage = renderFramebufferManager->get(fbKey, colorTarget, (depthTarget != nullptr) ? depthTarget : dummyDepthTarget.get());
                    FramebufferRenderer::DrawParams drawParams;
                    drawParams.worker = ext.workloadGraphicsWorker;
                    drawParams.fbStorage = &fbStorage;
                    drawParams.curWorkload = &workload;
                    drawParams.fbPairIndex = f;
                    drawParams.fbWidth = nativeColorWidth;
                    drawParams.fbHeight = nativeColorHeight;
                    drawParams.targetWidth = targetWidth;
                    drawParams.targetHeight = targetHeight;
                    drawParams.rasterShaderCache = ext.rasterShaderCache;
                    drawParams.resolutionScale = fixedResScale;
                    drawParams.aspectRatioSource = workloadConfig.aspectRatioSource;
                    drawParams.aspectRatioTarget = workloadConfig.aspectRatioTarget;
                    drawParams.extAspectPercentage = workloadConfig.extAspectPercentage;
                    drawParams.horizontalMisalignment = (colorTarget != nullptr) ? float(colorTarget->misalignX) : float(depthTarget->misalignX);
                    drawParams.presetScene = curFrame.presetScene;
                    drawParams.rtEnabled = workloadConfig.raytracingEnabled;
                    drawParams.submissionFrame = workload.submissionFrame;
                    drawParams.deltaTimeMs = deltaTimeMs;
                    drawParams.ubershadersOnly = ubershadersOnly;
                    drawParams.postBlendNoise = workloadConfig.postBlendNoise;
                    drawParams.postBlendNoiseNegative = workloadConfig.postBlendNoiseNegative;
                    drawParams.maxGameCall = std::min(gameCallCountMax - gameCallCursor, fbPair.gameCallCount);
                    framebufferRenderer->addFramebuffer(drawParams);
                }
                
                gameCallCursor += fbPair.gameCallCount;
            }

            // Create all GPU tile mappings and upload them.
            if (!workload.drawData.gpuTiles.empty()) {
                std::pair<size_t, size_t> gpuTileRange;
                gpuTileRange.first = 0;
                gpuTileRange.second = workload.drawData.gpuTiles.size();
                framebufferRenderer->createGPUTiles(workload.drawData.callTiles.data(), uint32_t(workload.drawData.gpuTiles.size()),
                    workload.drawData.gpuTiles.data(), &fbManager, ext.textureCache, workload.submissionFrame);

                // Upload the GPU tiles.
                ext.workloadTilesUploader->submit(ext.workloadGraphicsWorker, {
                    { workload.drawData.gpuTiles.data(), gpuTileRange, sizeof(interop::GPUTile), RenderBufferFlag::STORAGE, { }, &workload.drawBuffers.gpuTilesBuffer}
                });

                bufferUploaders.emplace_back(ext.workloadTilesUploader);
            }

            if (uploadVelocity) {
                bufferUploaders.emplace_back(ext.workloadVelocityUploader);
                uploadVelocity = false;
            }

            if (uploadExtras) {
                bufferUploaders.emplace_back(ext.workloadExtrasUploader);
                uploadExtras = false;
            }

            if (uploadProjections) {
                bufferUploaders.emplace_back(projectionProcessor.bufferUploader.get());
                uploadProjections = false;
            }

            if (uploadTransforms) {
                bufferUploaders.emplace_back(transformProcessor.bufferUploader.get());
                uploadTransforms = false;
            }

            if (uploadTiles) {
                bufferUploaders.emplace_back(tileProcessor.bufferUploader.get());
                uploadTiles = false;
            }

            if (uploadLookAts) {
                bufferUploaders.emplace_back(lookAtProcessor.bufferUploader.get());
                uploadLookAts = false;
            }

#       if RT_ENABLED
            if (workloadConfig.raytracingEnabled) {
                ext.rtShaderCache->setNextState();
            }
#       endif

            workerMutex.lock();
            ext.workloadGraphicsWorker->commandList->begin();
            ext.workloadGraphicsWorker->commandList->resetQueryPool(queryPool.get(), 0, 2);
            ext.workloadGraphicsWorker->commandList->writeTimestamp(queryPool.get(), 0);
            framebufferRenderer->endFramebuffers(ext.workloadGraphicsWorker, &workload.drawBuffers, &workload.outputBuffers, workloadConfig.raytracingEnabled);
            framebufferRenderer->recordSetup(ext.workloadGraphicsWorker, bufferUploaders, processRSP ? rspProcessor.get() : nullptr, processWorldVertices ? vertexProcessor.get() : nullptr, &workload.outputBuffers, workloadConfig.raytracingEnabled);
            
            // Record all framebuffer pairs.
            uint32_t framebufferIndex = 0;
            for (uint32_t f = 0; f < fbPairCount; f++) {
                const FramebufferPair &fbPair = workload.fbPairs[f];
                bool validTargets = getTargetsFromPair(f);
                fbManager.recordOperations(ext.workloadGraphicsWorker, &workload.fbChangePool, &workload.fbStorage, ext.shaderLibrary, ext.textureCache,
                    fbPair.startFbOperations, targetManager, fixedResScale, f, workload.submissionFrame);

                if (validTargets) {
                    const auto &colorImg = fbPair.colorImage;
                    const auto &depthImg = fbPair.depthImage;
                    bool colorFormatUpdated = false;
                    if (colorFb != nullptr) {
                        if (colorImg.formatChanged) {
                            colorFb->discardLastWrite();
                        }
                        else if (colorFb->isLastWriteDifferent(Framebuffer::Type::Color)) {
                            RenderTargetKey otherColorTargetKey(colorFb->addressStart, colorFb->width, colorFb->siz, colorFb->lastWriteType);
                            RenderTarget &otherColorTarget = targetManager.get(otherColorTargetKey);
                            if (!otherColorTarget.isEmpty()) {
                                const FixedRect &r = colorFb->lastWriteRect;
                                colorTarget->copyFromTarget(ext.workloadGraphicsWorker, &otherColorTarget, r.left(false), r.top(false), r.width(false, true), r.height(false, true), ext.shaderLibrary);
                                colorFb->discardLastWrite();
                                colorFormatUpdated = true;
                            }
                        }

                        if (colorImg.formatChanged) {
                            colorTarget->clearColorTarget(ext.workloadGraphicsWorker);
                            colorFb->readHeight = 0;
                        }

                        if (colorFb->height > colorFb->readHeight) {
                            uint32_t readRowCount = colorFb->height - colorFb->readHeight;
                            FramebufferChange *colorFbChange = colorFb->readChangeFromStorage(ext.workloadGraphicsWorker, workload.fbStorage, scratchFbChangePool,
                                Framebuffer::Type::Color, colorImg.fmt, f, colorFb->readHeight, readRowCount, ext.shaderLibrary);

                            if (colorFbChange != nullptr) {
                                colorTarget->copyFromChanges(ext.workloadGraphicsWorker, *colorFbChange, colorFb->width, readRowCount, colorFb->readHeight, ext.shaderLibrary);
                            }

                            colorFb->readHeight = colorFb->height;
                        }
                    }

                    bool depthFormatUpdated = false;
                    bool depthFbChanged = false;
                    bool depthFbTypeChanged = false;
                    if (depthFb != nullptr) {
                        depthFbTypeChanged = (depthFb->lastWriteType == Framebuffer::Type::Color);

                        bool imgFormatChanged = (colorFb == nullptr) ? colorImg.formatChanged : depthImg.formatChanged;
                        if (imgFormatChanged) {
                            depthFb->discardLastWrite();
                        }
                        else if (depthFb->isLastWriteDifferent(Framebuffer::Type::Depth)) {
                            RenderTargetKey otherDepthTargetKey(depthFb->addressStart, depthFb->width, depthFb->siz, depthFb->lastWriteType);
                            RenderTarget &otherDepthTarget = targetManager.get(otherDepthTargetKey);
                            if (!otherDepthTarget.isEmpty()) {
                                const FixedRect &r = depthFb->lastWriteRect;
                                depthTarget->copyFromTarget(ext.workloadGraphicsWorker, &otherDepthTarget, r.left(false), r.top(false), r.width(false, true), r.height(false, true), ext.shaderLibrary);
                                depthFb->discardLastWrite();
                                depthFormatUpdated = true;
                            }
                        }

                        if (imgFormatChanged) {
                            depthTarget->clearDepthTarget(ext.workloadGraphicsWorker);
                            depthFb->readHeight = 0;
                        }

                        if (depthFb->height > depthFb->readHeight) {
                            uint32_t readRowCount = depthFb->height - depthFb->readHeight;
                            FramebufferChange *depthFbChange = depthFb->readChangeFromStorage(ext.workloadGraphicsWorker, workload.fbStorage, scratchFbChangePool, Framebuffer::Type::Depth,
                                G_IM_FMT_DEPTH, f, depthFb->readHeight, readRowCount, ext.shaderLibrary);

                            if (depthFbChange != nullptr) {
                                depthTarget->copyFromChanges(ext.workloadGraphicsWorker, *depthFbChange, depthFb->width, readRowCount, depthFb->readHeight, ext.shaderLibrary);
                                depthFbChanged = true;
                            }

                            depthFb->readHeight = depthFb->height;
                        }
                    }
                    
                    framebufferRenderer->recordFramebuffer(ext.workloadGraphicsWorker, framebufferIndex++);

                    // Transition the render targets in case the present queue will show them so it doesn't have to perform transitions.
                    if (colorTarget != nullptr && depthTarget != nullptr) {
                        RenderTextureBarrier textureBarriers[] = {
                            RenderTextureBarrier(colorTarget->texture.get(), RenderTextureLayout::SHADER_READ),
                            RenderTextureBarrier(depthTarget->texture.get(), RenderTextureLayout::SHADER_READ)
                        };

                        ext.workloadGraphicsWorker->commandList->barriers(RenderBarrierStage::GRAPHICS, textureBarriers, uint32_t(std::size(textureBarriers)));
                    }
                    else {
                        RenderTarget *chosenTarget = (colorTarget != nullptr) ? colorTarget : depthTarget;
                        ext.workloadGraphicsWorker->commandList->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(chosenTarget->texture.get(), RenderTextureLayout::SHADER_READ));
                    }

                    // Do the resolve if using MSAA while target override is active and we're on the correct framebuffer pair index.
                    if (usingMSAA && (overrideTarget != nullptr) && ((uint32_t)overrideTargetFbPairIndex == f)) {
                        overrideTarget->resize(ext.workloadGraphicsWorker, colorTarget->width, colorTarget->height);
                        overrideTarget->resolveFromTarget(ext.workloadGraphicsWorker, colorTarget, ext.shaderLibrary);
                    }

                    const uint64_t writeTimestamp = fbManager.nextWriteTimestamp();
                    FixedRect depthFbRect;
                    if (colorFb != nullptr) {
                        colorFb->lastWriteRect.merge(fbPair.drawColorRect.scaled(fixedResScale.x, fixedResScale.y));
                        colorFb->lastWriteType = Framebuffer::Type::Color;
                        colorFb->lastWriteFmt = colorImg.fmt;
                        colorFb->lastWriteTimestamp = writeTimestamp;
                        depthFbRect = fbPair.drawDepthRect;
                    }
                    else {
                        depthFbRect = fbPair.drawColorRect;
                    }
                    
                    const bool depthWrite = ((colorFb == nullptr) || depthFbChanged || depthFbTypeChanged || fbPair.depthWrite) && (depthFb != nullptr);
                    if (depthWrite && !depthFbRect.isNull()) {
                        depthFb->lastWriteRect.merge(depthFbRect.scaled(fixedResScale.x, fixedResScale.y));
                        depthFb->lastWriteType = Framebuffer::Type::Depth;
                        depthFb->lastWriteFmt = G_IM_FMT_DEPTH;
                        depthFb->lastWriteTimestamp = writeTimestamp;
                    }
                }
                
                fbManager.recordOperations(ext.workloadGraphicsWorker, &workload.fbChangePool, &workload.fbStorage, ext.shaderLibrary, ext.textureCache,
                    fbPair.endFbOperations, targetManager, fixedResScale, f, workload.submissionFrame);
            }

            ext.workloadGraphicsWorker->commandList->writeTimestamp(queryPool.get(), 1);
            ext.workloadGraphicsWorker->commandList->end();
            const HitchClock::time_point submitStart = HitchClock::now();
            framebufferRenderer->waitForUploaders();
            ext.workloadGraphicsWorker->execute();
            ext.workloadGraphicsWorker->wait();
            workerMutex.unlock();
            submitWaitMs += std::chrono::duration<double, std::milli>(HitchClock::now() - submitStart).count();

            // Update the GPU profiler with the results from the timestamps of the frame.
            queryPool->queryResults();
            const uint64_t *frameTimestamps = queryPool->getResults();
            const double workloadGpuMs = double(frameTimestamps[1] - frameTimestamps[0]) / 1000000.0;
            gpuMs += workloadGpuMs;
            rendererGPUProfiler.log(workloadGpuMs);

            // Indicate to the texture cache it's safe to delete the textures if no locks are active.
            ext.textureCache->decrementLock();
        }

        if ((overrideTarget != nullptr) && !usingMSAA) {
            targetManager.removeOverride(overrideTargetKey);
        }

        framebufferRenderer->advanceFrame(workloadConfig.raytracingEnabled);
        rendererCPUProfiler.end();
        rendererCPUProfiler.log();
        rendererCPUProfiler.reset();

        if (hitchLog) {
            static uint64_t reports = 0;
            const HitchClock::time_point frameEnd = HitchClock::now();
            const double totalMs = std::chrono::duration<double, std::milli>(frameEnd - frameStart).count();
            const double lockMs = std::chrono::duration<double, std::milli>(frameStart - lockStart).count();
            static HitchClock::time_point avgStart = frameEnd;
            static uint64_t avgFrames = 0;
            static double avgTotal = 0.0, avgGpu = 0.0, avgSubmit = 0.0, maxTotal = 0.0;
            avgFrames++;
            avgTotal += totalMs;
            avgGpu += gpuMs;
            avgSubmit += submitWaitMs;
            maxTotal = std::max(maxTotal, totalMs);
            const double avgWindow = std::chrono::duration<double>(frameEnd - avgStart).count();
            if (avgWindow >= 1.0) {
                std::fprintf(stderr,
                    "[render:avg] frames/s=%.0f total=%.1fms gpu=%.1fms submit+wait=%.1fms cpu-record=%.1fms max=%.1fms\n",
                    avgFrames / avgWindow, avgTotal / avgFrames, avgGpu / avgFrames, avgSubmit / avgFrames,
                    (avgTotal - avgSubmit) / avgFrames, maxTotal);
                avgStart = frameEnd;
                avgFrames = 0;
                avgTotal = avgGpu = avgSubmit = maxTotal = 0.0;
            }
            if ((totalMs > 12.0) && (reports < 2000)) {
                reports++;
                uint64_t calls = 0;
                uint64_t tris = 0;
                uint64_t pairs = 0;
                uint64_t projections = 0;
                for (uint32_t w = 0; w < curFrame.workloads.size(); w++) {
                    const Workload &workload = workloads[curFrame.workloads[w]];
                    pairs += workload.fbPairCount;
                    for (uint32_t f = 0; f < workload.fbPairCount; f++) {
                        const FramebufferPair &fbPair = workload.fbPairs[f];
                        projections += fbPair.projectionCount;
                        for (uint32_t p = 0; p < fbPair.projectionCount; p++) {
                            const Projection &proj = fbPair.projections[p];
                            calls += proj.gameCallCount;
                            for (uint32_t d = 0; d < proj.gameCallCount; d++) {
                                tris += proj.gameCalls[d].callDesc.triangleCount;
                            }
                        }
                    }
                }
                std::fprintf(stderr,
                    "[hitch:render] total=%.1fms gpu=%.1fms submit+wait=%.1fms cpu-record=%.1fms lock-wait=%.1fms "
                    "workloads=%zu pairs=%llu projs=%llu calls=%llu tris=%llu\n",
                    totalMs, gpuMs, submitWaitMs, totalMs - submitWaitMs, lockMs, curFrame.workloads.size(),
                    static_cast<unsigned long long>(pairs), static_cast<unsigned long long>(projections),
                    static_cast<unsigned long long>(calls), static_cast<unsigned long long>(tris));
            }
        }
#   endif
    }

    void WorkloadQueue::threadAdvanceBarrier() {
        std::scoped_lock<std::mutex> cursorLock(cursorMutex);
        barrierCursor = (barrierCursor + 1) % workloads.size();
    }

    void WorkloadQueue::threadAdvanceWorkloadId(uint64_t newWorkloadId) {
        {
            std::scoped_lock<std::mutex> cursorLock(workloadIdMutex);
            workloadId = newWorkloadId;
        }

        workloadIdCondition.notify_all();
    }

    void WorkloadQueue::renderThreadLoop() {
        Thread::setCurrentThreadName("RT64 Workload");

        WorkloadConfiguration workloadConfig;
        int64_t logicalTicks = 0;
        int64_t displayTicks = 0;
        uint32_t originalRateForTicks = 0;
        uint32_t displayRateForTicks = 0;
        int processCursor = -1;
        while (threadsRunning) {
            {
                std::unique_lock<std::mutex> cursorLock(cursorMutex);
                cursorCondition.wait(cursorLock, [&]() {
                    return (writeCursor != threadCursor) || !threadsRunning;
                });

                if (threadsRunning) {
                    processCursor = threadCursor;
                    threadCursor = (threadCursor + 1) % workloads.size();
                }
            }

            if (processCursor >= 0) {
                StageTimer stages("render-loop");
                std::unique_lock<std::mutex> threadLock(threadMutex);
                Workload &workload = workloads[processCursor];
                stages.mark("threadLock");
                ext.presentQueue->waitForPresentId(workload.presentId);
                stages.mark("waitPresentId");

                if (!threadsRunning) {
                    continue;
                }

                ElapsedTimer workloadTimer;
                workloadProfiler.start();
                threadConfigurationUpdate(workload.viFbSize, workloadConfig);
                stages.mark("configUpdate");

                // FIXME: This is a very hacky way to find out if we need to advance the frame if the workload was paused for the first time.
                if (!workload.paused || (!gameFrames[curFrameIndex].workloads.empty() && (gameFrames[curFrameIndex].workloads[0] != (uint32_t)processCursor))) {
                    prevFrameIndex = curFrameIndex;
                    curFrameIndex = (curFrameIndex + 1) % gameFrames.size();
                }
                
                // TODO: The frame detection needs to be more elaborate than just matching one workload to one frame.
                GameFrame &curFrame = gameFrames[curFrameIndex];
                const GameFrame &prevFrame = gameFrames[prevFrameIndex];
                uint32_t workloadIndex = processCursor;
                curFrame.set(*this, &workloadIndex, 1);

                // Detect the color image to interpolate for this workload.
                RenderTargetKey interpolationTargetKey;
                int32_t interpolationTargetFbPairIndex = -1;
                bool interpolationEarlyCandidateFound = false;
                bool interpolationFramebufferFound = false;
                bool interpolationFramebufferEnabled = false;
                uint32_t interpolationCandidateAddress = 0;
                {
                    std::scoped_lock<std::mutex> managerLock(ext.sharedResources->managerMutex);
                    FramebufferManager &fbManager = ext.sharedResources->framebufferManager;
                    std::vector<uint32_t> &colorVector = ext.sharedResources->colorImageAddressVector;
                    std::unordered_set<uint32_t> &colorSet = ext.sharedResources->colorImageAddressSet;
                    std::unordered_set<uint32_t> &fillOnlySet = ext.sharedResources->fillOnlyColorAddresses;
                    std::unordered_set<uint32_t> &noSceneSet = ext.sharedResources->noSceneColorAddresses;
                    std::unordered_set<uint32_t> &fillOnlyPrev = ext.sharedResources->fillOnlyColorAddressesPrev;
                    std::unordered_set<uint32_t> &noScenePrev = ext.sharedResources->noSceneColorAddressesPrev;
                    colorVector.clear();
                    colorSet.clear();
                    std::unordered_set<uint32_t> blockedByFullScreenFill;
                    static uint32_t interpolationPairDiagnosticWorkloads = 0;
                    static const bool interpolationDiag =
                        std::getenv("TUROK2_INTERPOLATION_DIAGNOSTICS") != nullptr;
                    static const bool pairTrace =
                        std::getenv("TUROK2_PAIR_TRACE") != nullptr;
                    const bool printInterpolationPairs = interpolationDiag &&
                        (interpolationPairDiagnosticWorkloads < 20);
                    for (int32_t f = workload.fbPairCount - 1; f >= 0; f--) {
                        const FramebufferPair &fbPair = workload.fbPairs[f];
                        const bool interpolationCandidate = fbPair.earlyPresentCandidate();
                        const bool presentableScene = fbPair.isPresentableScene();
                        if (printInterpolationPairs) {
                            std::fprintf(stderr,
                                "[rt64:pair] workload=%u pair=%d/%u color=%08X width=%u siz=%u rect_empty=%d early=%d scene=%d fill=%d\n",
                                interpolationPairDiagnosticWorkloads, f, workload.fbPairCount,
                                fbPair.colorImage.address, fbPair.colorImage.width, fbPair.colorImage.siz,
                                fbPair.drawColorRect.isEmpty() ? 1 : 0,
                                interpolationCandidate ? 1 : 0,
                                presentableScene ? 1 : 0,
                                fbPair.fillRectOnly ? 1 : 0);
                        }
                        // Is the flat frame a frame where the game never submitted
                        // the world, or one where it did and RT64 lost it? Counts
                        // triangles in the 3D projections of every scene pair and
                        // prints the ones that collapse against the recent normal.
                        static const bool triCount = std::getenv("TUROK2_TRI_COUNT") != nullptr;
                        if (triCount && fbPair.hasSceneProjection()) {
                            uint32_t worldTris = 0;
                            uint32_t worldCalls = 0;
                            uint32_t sceneProjections = 0;
                            for (uint32_t p = 0; p < fbPair.projectionCount; p++) {
                                const Projection &proj = fbPair.projections[p];
                                if ((proj.type != Projection::Type::Perspective) &&
                                    (proj.type != Projection::Type::Triangle)) {
                                    continue;
                                }
                                sceneProjections++;
                                for (uint32_t g = 0; g < proj.gameCallCount; g++) {
                                    worldTris += proj.gameCalls[g].callDesc.triangleCount;
                                    worldCalls++;
                                }
                            }

                            static uint64_t scenePairs = 0;
                            static double runningAvg = 0.0;
                            scenePairs++;
                            // Flag against the established normal, then fold this
                            // pair in, so a collapse cannot hide inside its own
                            // average.
                            const bool haveBaseline = scenePairs > 30;
                            const bool empty = fbPair.drawColorRect.isEmpty();
                            const bool collapsed = haveBaseline && (worldTris < (runningAvg * 0.25));
                            // Tris left the game but painted nothing: RSP/RT64
                            // lost the raster. That is the other half of the test.
                            const bool lost = empty && (worldTris >= 50);
                            const bool fillOnly = fbPair.fillRectOnly;
                            runningAvg = (scenePairs == 1) ? worldTris : (runningAvg * 0.95 + worldTris * 0.05);

                            if (collapsed || lost || fillOnly || ((scenePairs % 240) == 0)) {
                                const Turok2AdonCover cover = turok2_adon_cover_copy();
                                const char *tag = lost ? "LOST" : (collapsed ? "COLLAPSE" : (fillOnly ? "FILL" : "hb"));
                                std::fprintf(stderr,
                                    "[tri:count] %s n=%llu tris=%u calls=%u proj=%u avg=%.0f "
                                    "empty=%d fill=%d w=%d h=%d draw=%u cinema=%u fog=%02X%02X%02X cam=%08X\n",
                                    tag,
                                    (unsigned long long)scenePairs, worldTris, worldCalls,
                                    sceneProjections, runningAvg,
                                    empty ? 1 : 0, fillOnly ? 1 : 0,
                                    empty ? 0 : fbPair.drawColorRect.width(false, true),
                                    empty ? 0 : fbPair.drawColorRect.height(false, true),
                                    cover.draw, cover.cinema,
                                    cover.fog_r, cover.fog_g, cover.fog_b, cover.cam);
                            }
                        }

                        // Logged before the skip below: a pair whose geometry was
                        // submitted but rasterized nothing has an empty color
                        // rect, and every trace so far discarded exactly those.
                        if (pairTrace) {
                            // Count rectangle draws that cover the colour image.
                            // A frame-counter driven full-screen overlay laid on
                            // top of a normal scene is what makes a healthy frame
                            // read as a flat colour on screen.
                            uint32_t fullRects = 0;
                            for (uint32_t p = 0; p < fbPair.projectionCount; p++) {
                                const Projection &proj = fbPair.projections[p];
                                if (proj.type != Projection::Type::Rectangle) {
                                    continue;
                                }
                                for (uint32_t g = 0; g < proj.gameCallCount; g++) {
                                    const FixedRect &r = proj.gameCalls[g].callDesc.rect;
                                    if (r.isEmpty()) {
                                        continue;
                                    }
                                    if ((r.width(false, true) >= int32_t(fbPair.colorImage.width) - 8) &&
                                        (r.height(false, true) >= 200)) {
                                        fullRects++;
                                    }
                                }
                            }

                            const Turok2AdonCover cover = turok2_adon_cover_copy();
                            std::fprintf(stderr,
                                "[rect] color=%08X pair=%d/%u calls=%u scene=%d empty=%d w=%d h=%d fullRects=%u "
                                "draw=%u fc=%u cinema=%u fade=%.3f fst=%u cam=%08X flash=%d/%u rgb=%02X%02X%02X "
                                "fog=%02X%02X%02X skip=%u rebuild=%u\n",
                                fbPair.colorImage.address, f, workload.fbPairCount,
                                fbPair.gameCallCount,
                                fbPair.hasSceneProjection() ? 1 : 0,
                                fbPair.drawColorRect.isEmpty() ? 1 : 0,
                                fbPair.drawColorRect.isEmpty() ? 0 : fbPair.drawColorRect.width(false, true),
                                fbPair.drawColorRect.isEmpty() ? 0 : fbPair.drawColorRect.height(false, true),
                                fullRects,
                                cover.draw, cover.frame_count, cover.cinema,
                                cover.fade_alpha, cover.fade_status, cover.cam,
                                cover.flash_mode, cover.flash,
                                cover.flash_r, cover.flash_g, cover.flash_b,
                                cover.fog_r, cover.fog_g, cover.fog_b,
                                cover.lsb_skip, cover.lsb_rebuild);
                        }

                        if (fbPair.drawColorRect.isEmpty()) {
                            continue;
                        }

                        interpolationEarlyCandidateFound |= interpolationCandidate;

                        const auto &colorImg = fbPair.colorImage;
                        const bool firstTouch = colorSet.insert(colorImg.address).second;
                        if (firstTouch && fbPair.isFullScreenFill()) {
                            blockedByFullScreenFill.insert(colorImg.address);
                        }

                        // Isolated Adon / stairs flats: walk every 3D call to
                        // count tris, then hold the swapchain. Failed the
                        // eye-test and costs a full projection walk per pair
                        // at unique 120. Off unless TUROK2_TRI_HOLD=1.
                        static const bool triHoldOn = [] {
                            const char *value = std::getenv("TUROK2_TRI_HOLD");
                            return value != nullptr && value[0] != '\0' &&
                                   std::strcmp(value, "0") != 0;
                        }();
                        static const bool triHoldLog =
                            std::getenv("TUROK2_FPS_DIAGNOSTICS") != nullptr;
                        uint32_t worldTris = 0;
                        static uint64_t scenePairs = 0;
                        static double runningAvg = 0.0;
                        static uint32_t collapseStreak = 0;
                        bool holdCollapse = false;
                        if (triHoldOn && fbPair.hasSceneProjection()) {
                            for (uint32_t p = 0; p < fbPair.projectionCount; p++) {
                                const Projection &proj = fbPair.projections[p];
                                if ((proj.type != Projection::Type::Perspective) &&
                                    (proj.type != Projection::Type::Triangle)) {
                                    continue;
                                }
                                for (uint32_t g = 0; g < proj.gameCallCount; g++) {
                                    worldTris += proj.gameCalls[g].callDesc.triangleCount;
                                }
                            }
                        }
                        if (triHoldOn && fbPair.hasSceneProjection()) {
                            scenePairs++;
                            const bool collapsed =
                                (scenePairs > 45) &&
                                (runningAvg > 80.0) &&
                                ((worldTris < 20u) ||
                                 (worldTris < (runningAvg * 0.08)));
                            if (collapsed) {
                                collapseStreak++;
                            }
                            else {
                                collapseStreak = 0;
                            }
                            holdCollapse = collapsed && (collapseStreak <= 2);
                            runningAvg = (scenePairs == 1)
                                ? double(worldTris)
                                : (runningAvg * 0.95 + double(worldTris) * 0.05);
                            if (holdCollapse && triHoldLog) {
                                std::fprintf(stderr,
                                    "[tri:hold] streak=%u tris=%u avg=%.0f color=%08X\n",
                                    collapseStreak, worldTris, runningAvg,
                                    colorImg.address);
                            }
                        }

                        // SkipBuffering presents every color in this vector. Keep
                        // fill / letterbox / copy-only pairs out of it, and do not
                        // revive a 3D pair that a newer full-screen clear wiped.
                        if (presentableScene &&
                            !holdCollapse &&
                            (blockedByFullScreenFill.find(colorImg.address) == blockedByFullScreenFill.end()) &&
                            (std::find(colorVector.begin(), colorVector.end(), colorImg.address) == colorVector.end())) {
                            colorVector.push_back(colorImg.address);
                        }

                        // Remember across workloads whether this color image is
                        // still just a clear. VI can select it one or more
                        // workloads after the cut that filled it. Pairs are
                        // walked newest first, so only the newest pair for an
                        // address decides its state.
                        // Ground truth for what the game submitted, independent of
                        // any present-side reasoning. Uncapped, unlike the
                        // interpolation pair print above.
                        if (pairTrace) {
                            std::fprintf(stderr,
                                "[pair] color=%08X pair=%d/%u calls=%u scene=%d fillRectOnly=%d fullFill=%d newest=%d\n",
                                colorImg.address, f, workload.fbPairCount,
                                fbPair.gameCallCount,
                                fbPair.hasSceneProjection() ? 1 : 0,
                                fbPair.fillRectOnly ? 1 : 0,
                                fbPair.isFullScreenFill() ? 1 : 0,
                                firstTouch ? 1 : 0);
                        }

                        // Diagnostic bookkeeping for TUROK2_PRESENT_TRACE. Pairs are
                        // walked newest first, so only the newest pair for an
                        // address decides its state.
                        if (firstTouch) {
                            // Retire the state this address had before being
                            // rewritten. That older render is the one VI shows
                            // while this workload draws the new one.
                            const bool wasFillOnly = fillOnlySet.find(colorImg.address) != fillOnlySet.end();
                            const bool wasNoScene = noSceneSet.find(colorImg.address) != noSceneSet.end();
                            if (wasFillOnly) { fillOnlyPrev.insert(colorImg.address); }
                            else { fillOnlyPrev.erase(colorImg.address); }
                            if (wasNoScene) { noScenePrev.insert(colorImg.address); }
                            else { noScenePrev.erase(colorImg.address); }

                            if (fbPair.fillRectOnly && (fbPair.gameCallCount > 0)) {
                                fillOnlySet.insert(colorImg.address);
                            }
                            else {
                                fillOnlySet.erase(colorImg.address);
                            }

                            if (!fbPair.hasSceneProjection() && (fbPair.gameCallCount > 0)) {
                                noSceneSet.insert(colorImg.address);
                            }
                            else {
                                noSceneSet.erase(colorImg.address);
                            }
                        }

                        if (!interpolationCandidate || !interpolationTargetKey.isEmpty()) {
                            continue;
                        }

                        Framebuffer *interpolationFb = fbManager.find(colorImg.address);
                        interpolationCandidateAddress = colorImg.address;
                        interpolationFramebufferFound |= interpolationFb != nullptr;
                        interpolationFramebufferEnabled |= (interpolationFb != nullptr) && interpolationFb->interpolationEnabled;
                        if ((interpolationFb != nullptr) && interpolationFb->interpolationEnabled) {
                            interpolationTargetKey.fbType = Framebuffer::Type::Color;
                            interpolationTargetKey.address = fbPair.colorImage.address;
                            interpolationTargetKey.siz = fbPair.colorImage.siz;
                            interpolationTargetKey.width = fbPair.colorImage.width;
                            interpolationTargetFbPairIndex = f;
                        }
                    }
                    if (printInterpolationPairs) {
                        interpolationPairDiagnosticWorkloads++;
                    }
                }

                float prevFrameWeight = 0.0f;
                float curFrameWeight = 1.0f;
                float deltaTimeMs = 1.0f / 30.0f;
                stages.mark("pairSelect");
                const bool requiresFrameMatching = (workloadConfig.targetRate > 0) || workloadConfig.raytracingEnabled;
                bool generateInterpolatedFrames = false;
                bool velocityUploaderUsed = false;
                bool tileInterpolationUsed = false;
                bool lookAtInterpolationUsed = false;
                if (requiresFrameMatching) {
                    matchingProfiler.reset();
                    matchingProfiler.start();
                    curFrame.match(ext.workloadGraphicsWorker, *this, prevFrame, ext.workloadVelocityUploader, velocityUploaderUsed, tileInterpolationUsed, lookAtInterpolationUsed);
                    matchingProfiler.end();
                    matchingProfiler.log();

                    const bool displayRateAboveOriginal = (workload.viOriginalRate > 0) && (workloadConfig.targetRate > workload.viOriginalRate);
                    generateInterpolatedFrames = !workload.paused && displayRateAboveOriginal && !interpolationTargetKey.isEmpty();

                    const bool resetTicks = !generateInterpolatedFrames || (originalRateForTicks != workload.viOriginalRate) || (displayRateForTicks != workloadConfig.targetRate) || !displayRateAboveOriginal;
                    if (resetTicks) {
                        logicalTicks = 0;
                        displayTicks = 0;
                        originalRateForTicks = workload.viOriginalRate;
                        displayRateForTicks = workloadConfig.targetRate;
                    }
                }

                // Estimate amount of frames to render based on how many display frames it'd take to reach the next logical frame.
                uint32_t displayFrames = 1;
                if (generateInterpolatedFrames) {
                    logicalTicks += workloadConfig.targetRate;
                    displayFrames = uint32_t((logicalTicks - displayTicks) / workload.viOriginalRate);
                    deltaTimeMs = 1.0f / float(workloadConfig.targetRate);

                    assert((logicalTicks > displayTicks) && "Logical ticks must always remain bigger than the display ticks.");
                    assert(((logicalTicks - displayTicks) <= (workloadConfig.targetRate + workload.viOriginalRate)) && "The gap between logical ticks and display ticks can't be bigger than the target rate.");
                    assert((displayFrames > 0) && "At least one display frame must be generated.");
                }
                else if (workload.viOriginalRate > 0) {
                    deltaTimeMs = 1.0f / float(workload.viOriginalRate);
                }

                // Turok 2 validation aid: confirm that the game keeps its original
                // 30/15 Hz scheduler while RT64 produces the extra display frames.
                // Kept behind an environment variable so normal builds stay quiet.
                static const bool interpolationDiagnostics = std::getenv("TUROK2_INTERPOLATION_DIAGNOSTICS") != nullptr;
                static uint64_t interpolationDiagnosticCounter = 0;
                if (interpolationDiagnostics) {
                    interpolationDiagnosticCounter++;
                    if ((interpolationDiagnosticCounter <= 30) || ((interpolationDiagnosticCounter % 120) == 0)) {
                        std::fprintf(stderr,
                            "[rt64:interp] workload=%llu original=%u target=%u pair=%d fb=%d fb_enabled=%d key=%d address=%08X interpolation=%d display_frames=%u paused=%d\n",
                            static_cast<unsigned long long>(interpolationDiagnosticCounter),
                            workload.viOriginalRate,
                            workloadConfig.targetRate,
                            interpolationEarlyCandidateFound ? 1 : 0,
                            interpolationFramebufferFound ? 1 : 0,
                            interpolationFramebufferEnabled ? 1 : 0,
                            interpolationTargetKey.isEmpty() ? 0 : 1,
                            interpolationCandidateAddress,
                            generateInterpolatedFrames ? 1 : 0,
                            displayFrames,
                            workload.paused ? 1 : 0);
                    }
                }

                ext.sharedResources->viOriginalRate = workload.viOriginalRate;
                
                // Get the current and previous set of frame counters. The other set can be in use by the present queue. Skip if no new present event has arrived before this workload event.
                InterpolatedFrameCounters &prevFrameCounters = ext.sharedResources->interpolatedFrames[ext.sharedResources->interpolatedFramesIndex];
                const bool useDifferentCounters = (lastPresentId != workload.presentId);
                if (useDifferentCounters) {
                    ext.sharedResources->interpolatedFramesIndex = ext.sharedResources->interpolatedFramesIndex ^ 1;
                    lastPresentId = workload.presentId;
                }
                // If the same set of counters is used, we wait until the presentation of its targets is finished so the targets are available to use. Waiting is ignored
                // if the frame counter has never presented anything yet, as it'll only be a valid value if the previous present event actually did something.
                else if (generateInterpolatedFrames) {
                    std::unique_lock<std::mutex> interpolatedLock(ext.sharedResources->interpolatedMutex);
                    ext.sharedResources->interpolatedCondition.wait(interpolatedLock, [&]() {
                        return (prevFrameCounters.presented == 0) || (prevFrameCounters.presented >= prevFrameCounters.available);
                    });
                }

                InterpolatedFrameCounters &curFrameCounters = ext.sharedResources->interpolatedFrames[ext.sharedResources->interpolatedFramesIndex];
                curFrameCounters.skipped = false;
                curFrameCounters.presented = 0;
                curFrameCounters.available = 0;
                curFrameCounters.count = displayFrames;

                // Create as many render targets as required to store the interpolated targets.
                auto &interpolatedTargets = ext.sharedResources->interpolatedColorTargets;
                const bool usingMSAA = (ext.sharedResources->renderTargetManager.multisampling.sampleCount > 1);
                const bool usesHDR = ext.sharedResources->renderTargetManager.usesHDR;
                uint32_t requiredFrames = (usingMSAA && generateInterpolatedFrames) ? displayFrames : (displayFrames - 1);
                if ((requiredFrames > 0) && (interpolatedTargets.size() < requiredFrames)) {
                    uint32_t previousSize = uint32_t(interpolatedTargets.size());
                    interpolatedTargets.resize(requiredFrames);
                    for (uint32_t i = previousSize; i < requiredFrames; i++) {
                        interpolatedTargets[i] = std::make_unique<RenderTarget>(interpolationTargetKey.address, Framebuffer::Type::Color, RenderMultisampling(), usesHDR);
                    }
                }
                
                stages.mark("matchAndCounters");
                uint32_t targetIndex = 0;
                uint32_t framesRendered = 0;
                for (uint32_t frame = 0; frame < displayFrames; frame++) {
                    RenderTarget *overrideTarget = nullptr;
                    uint32_t overrideModifier = 0;
                    if (generateInterpolatedFrames) {
                        prevFrameWeight = std::clamp((workloadConfig.targetRate + displayTicks - logicalTicks) / float(workloadConfig.targetRate), 0.0f, 1.0f);
                        displayTicks += workload.viOriginalRate;
                        curFrameWeight = std::clamp((workloadConfig.targetRate + displayTicks - logicalTicks) / float(workloadConfig.targetRate), 0.0f, 1.0f);

                        // Override the render target.
                        if (usingMSAA || (frame > 0)) {
                            overrideTarget = interpolatedTargets[targetIndex].get();
                            overrideModifier = (targetIndex + 1);

                            if (useDifferentCounters && (prevFrameCounters.available > 0) && (targetIndex < prevFrameCounters.available)) {
                                // Same escape as the pre-loop wait: presented==0 means the
                                // previous present never used these interpolated targets
                                // (skip-buffering / index xor). Waiting forever here freezes
                                // threadAdvanceBarrier, fills the workload queue, and leaves
                                // every game thread in osRecvMesg. MSAA stays enabled.
                                if (prevFrameCounters.presented == 0) {
                                    static uint32_t skipped = 0;
                                    if (skipped < 16) {
                                        std::fprintf(stderr,
                                            "[rt64] interpolated reuse skip presented=0 available=%u target=%u\n",
                                            prevFrameCounters.available, targetIndex);
                                        skipped++;
                                    }
                                } else {
                                    std::unique_lock<std::mutex> interpolatedLock(ext.sharedResources->interpolatedMutex);
                                    const auto wait_started = std::chrono::steady_clock::now();
                                    while (prevFrameCounters.presented <= targetIndex) {
                                        const bool ready = ext.sharedResources->interpolatedCondition.wait_for(
                                            interpolatedLock, std::chrono::milliseconds(2000), [&]() {
                                                return prevFrameCounters.presented > targetIndex;
                                            });
                                        if (ready) {
                                            break;
                                        }
                                        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                            std::chrono::steady_clock::now() - wait_started).count();
                                        std::fprintf(stderr,
                                            "[rt64] interpolated present wait stall presented=%u available=%u target=%u elapsed_ms=%lld\n",
                                            prevFrameCounters.presented, prevFrameCounters.available, targetIndex,
                                            static_cast<long long>(elapsed));
                                        if (elapsed >= 6000) {
                                            std::fprintf(stderr,
                                                "[rt64] interpolated present wait giving up; reusing target %u\n",
                                                targetIndex);
                                            break;
                                        }
                                    }
                                }
                            }

                            targetIndex++;
                        }
                    }
                    else if (workload.paused) {
                        curFrameWeight = workload.debuggerRenderer.interpolationWeight;
                        prevFrameWeight = 1.0f - curFrameWeight;
                    }
                    else {
                        prevFrameWeight = 0.0f;
                        curFrameWeight = 1.0f;
                    }

                    const bool uploadExtras = (frame == 0) && workloadConfig.raytracingEnabled;
                    if (uploadExtras) {
                        BufferUploader::Upload extrasUpload = { workload.drawData.extraParams.data(), { 0, workload.drawData.extraParams.size() }, sizeof(interop::ExtraParams), RenderBufferFlag::STORAGE, {}, &workload.drawBuffers.extraParamsBuffer };
                        ext.workloadExtrasUploader->submit(ext.workloadGraphicsWorker, { extrasUpload });
                    }

                    threadRenderFrame(curFrame, prevFrame, workloadConfig, workload.debuggerRenderer, workload.debuggerCamera, curFrameWeight, prevFrameWeight, deltaTimeMs,
                        interpolationTargetKey, interpolationTargetFbPairIndex, overrideTarget, overrideModifier, velocityUploaderUsed, uploadExtras, tileInterpolationUsed, lookAtInterpolationUsed);

                    // After one frame is rendered, we indicate the workload has been processed so the present thread can start presenting frames as soon as it can.
                    if (frame == 0) {
                        threadAdvanceWorkloadId(workload.workloadId);
                    }

                    // For every additional frame, we increase the frames available and notify the present queue.
                    if (generateInterpolatedFrames && (usingMSAA || (frame > 0))) {
                        {
                            std::scoped_lock<std::mutex> managerLock(ext.sharedResources->interpolatedMutex);
                            curFrameCounters.skipped = false;
                            curFrameCounters.available++;
                        }

                        ext.sharedResources->interpolatedCondition.notify_all();
                    }

                    framesRendered++;
                }

                if (interpolationDiagnostics && (displayFrames >= 2)) {
                    static uint64_t interpolationRenderDiagnosticCounter = 0;
                    interpolationRenderDiagnosticCounter++;
                    if ((interpolationRenderDiagnosticCounter <= 60) || ((interpolationRenderDiagnosticCounter % 120) == 0)) {
                        std::fprintf(stderr,
                            "[rt64:interp-render] original=%u display=%u rendered=%u synthetic_skipped=0 final_preserved=1 full_object_interpolation=1\n",
                            workload.viOriginalRate,
                            displayFrames,
                            framesRendered);
                    }
                }

                stages.mark("renderFrames");
                threadConfigurationValidate();
                stages.mark("configValidate");

                if (!workload.paused) {
                    threadAdvanceBarrier();
                }
                stages.mark("advanceBarrier");
                stages.report(12.0);

                processCursor = -1;
                workloadProfiler.end();
                workloadProfiler.log();
                workloadProfiler.reset();
            }
        }
    }
    
    void WorkloadQueue::idleThreadLoop() {
        // Beware traveler as you enter the zone of dirty driver hacks. Given N64 games are not exactly a demanding thing to render
        // nowadays for modern GPUs and due to how the plugin's cooperative multiqueue system works, it's sometimes just not possible
        // to keep the GPU busy at all times. It is often the case that the GPU might've already rendered all the frames it needed to
        // generate before the screen update event from the emulator even arrives on time.
        // 
        // Under this situation, some drivers are a bit too trigger-happy to downclock the GPU and lower the power consumption, eventually
        // resulting in very low power states that cause unwanted frametime spikes that can no longer reach the target framerate. This
        // results in visible judder during gameplay.
        //
        // This thread will take care of sending some GPU work that does nothing useful while the GPU is not actually busy generating
        // new frames. The waiting interval is close to the minimum resolution the OS provides and big enough to not cause any significant
        // delays or unwanted power consumption: it's just enough to keep the driver from downclocking to a power state level that is
        // usually intended for 2D work or video playback.
        //
        // This workaround is not required if the driver is configured to be at the "Max Performance" power state.

        Thread::setCurrentThreadName("RT64 Idle");

        const ShaderRecord &idle = ext.shaderLibrary->idle;
        RenderCommandList *commandList = ext.workloadGraphicsWorker->commandList.get();
        while (threadsRunning) {
            {
                std::unique_lock<std::mutex> idleLock(idleMutex);
                idleCondition.wait(idleLock, [&]() {
                    return idleActive || !threadsRunning;
                });
            }

            if (threadsRunning) {
                if (workerMutex.try_lock()) {
                    commandList->begin();
                    commandList->setPipeline(idle.pipeline.get());
                    commandList->setComputePipelineLayout(idle.pipelineLayout.get());
                    commandList->dispatch(1, 1, 1);
                    commandList->end();
                    ext.workloadGraphicsWorker->execute();
                    ext.workloadGraphicsWorker->wait();
                    workerMutex.unlock();
                }
                
                Thread::sleepMilliseconds(1);
            }
        }
    }
};
