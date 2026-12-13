# Hybrid port: functions rewritten in native C from mgrz18/turok2-decomp.
# Each listed func_ is renamed to func_<vram>_recomp in a configure-time copy
# of RecompiledFuncs, and the native version in hybrid/ takes its symbol.
# TUROK2_HYBRID_OFF=1 at runtime routes every override back to the recompiled body.

set(TUROK2_HYBRID_OVERRIDES
    00200500 # CList__Construct
    00200518 # CList__AddHead
    00200574 # CList__AddTail
    002005D0 # CList__InsertBefore
    00200684 # CList__InsertAfter
    00200738 # CList__Remove
    0041C798 # OptionsMenu_ResolutionText: hide the item
    0041A1D8 # PauseMenu_ResolutionText: hide the item
    0041BD2C # OptionsMenu_Init: dump the Options item table once
    0041BF6C # OptionsMenu_ControlTypeText: hide, force expert
    0028932C # EngineMode01_Legal_Retrace: never route to the Expansion Pak screen
    0041C0F4 # OptionsMenu_LookSpringText: hide, force off
    0041C1BC # OptionsMenu_AutoAimText: hide, force off
    0041C718 # OptionsMenu_WeaponSelectText: hide, force norm
    0028917C # EngineMode00_PakCheck_Retrace: finish the boot Controller Pak check at once
    00289258 # EngineMode00_PakCheck_Draw: no "controller pak found" text
    002333C0 # Swoosh_NewNode: points committed at the authored rate, the tail follows every frame
    00233BD4 # Swoosh_Update: fade tail and detach counter on the authored clock
    002323E0 # CParticle_FireUpdateEvent: child spawns, sounds and events at the authored rate
    00232934 # CParticle_SpawnAlongPath: trail copies every Update, authored copies per second
    00284EB8 # Controller_ProcessInput: double-tap, hold and repeat timers at the authored 60 Hz VI
    00285E60 # EngineMode07_Title_Draw: tells the frontend the title is up for the wide title art
    0024C648 # CPlayer_DrawHud: corner HUD pieces anchored to the wide screen edges
    00247438 # CPlayer_DrawScope: kept centred inside the HUD pass
    0024A86C # CPlayer_DrawTargetMarkers: kept centred inside the HUD pass
    0024B3E4 # CBarrel_DrawRing: weapon wheel kept centred
    00254D5C # CBarrel_DrawEight: weapon wheel kept centred
    00289758 # EngineMode08_MainMenu_Draw: marks the main menu for the local menu art
    0024CF58 # CPlayer_UpdateOrbitCamera: orbit turn and zoom at the authored rate
    002862A4 # Credits_Update: credits roll at the authored rate
    004143DC # MenuItem_DrawImage: skip the title menu backdrop under the menu art
    002800A0 # CCameraPool_AdvanceText: draws the menu art between the scene and the menus
    004156FC # Menu_Draw: collect item rectangles for the mouse
    0041531C # Menu_Update: mouse hover moves the cursor, click confirms
    0027874C # COnScreen__DrawText: TUROK2_FONT_SHEET draws every glyph for the HD font capture
    00416168 # MenuItem_DrawText: record each selectable item's rectangle
    00416644 # MenuPool_OpenMenu: confirm the Rumble Pak notice instead of showing it
)

file(GLOB TUROK2_HYBRID_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/*.c" "${CMAKE_CURRENT_LIST_DIR}/*.cpp")

function(turok2_hybrid_rewrite_sources out_var)
    set(rewritten_dir "${CMAKE_BINARY_DIR}/hybrid_recompiled")
    file(MAKE_DIRECTORY "${rewritten_dir}")
    set(result "")
    foreach(source IN LISTS ARGN)
        file(READ "${source}" content)
        set(changed FALSE)
        foreach(vram IN LISTS TUROK2_HYBRID_OVERRIDES)
            set(original "RECOMP_FUNC void func_${vram}(")
            string(FIND "${content}" "${original}" found)
            if(NOT found EQUAL -1)
                string(REPLACE "${original}" "RECOMP_FUNC void func_${vram}_recomp(" content "${content}")
                set(changed TRUE)
            endif()
        endforeach()
        if(changed)
            get_filename_component(name "${source}" NAME)
            set(target "${rewritten_dir}/${name}")
            file(WRITE "${target}.tmp" "${content}")
            file(COPY_FILE "${target}.tmp" "${target}" ONLY_IF_DIFFERENT)
            list(APPEND result "${target}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
        else()
            list(APPEND result "${source}")
        endif()
    endforeach()
    list(APPEND result ${TUROK2_HYBRID_SOURCES})
    set(${out_var} "${result}" PARENT_SCOPE)
endfunction()
