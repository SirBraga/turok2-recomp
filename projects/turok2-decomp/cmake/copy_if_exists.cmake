# Copies SRC to DST when SRC exists. The launcher art is a local, untracked
# file: builds without it ship the plain dark launcher.
if(EXISTS "${SRC}")
    file(COPY_FILE "${SRC}" "${DST}" ONLY_IF_DIFFERENT)
endif()
