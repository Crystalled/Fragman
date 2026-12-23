if(NOT DEFINED BUNDLE_DIR OR "${BUNDLE_DIR}" STREQUAL "")
    return()
endif()

foreach(_unused_dir qmltooling networkinformation generic)
    file(REMOVE_RECURSE "${BUNDLE_DIR}/${_unused_dir}")
endforeach()

foreach(_unused_file
    ffmpeg/bin/ffprobe.exe
    dxcompiler.dll
    dxil.dll
    imageformats/qgif.dll
    imageformats/qicns.dll
    imageformats/qico.dll
    imageformats/qtga.dll
    imageformats/qtiff.dll
    imageformats/qwbmp.dll
    tls/qcertonlybackend.dll
    tls/qopensslbackend.dll
)
    file(REMOVE "${BUNDLE_DIR}/${_unused_file}")
endforeach()

if(EXISTS "${BUNDLE_DIR}/data/obs-plugins/win-capture/graphics-hook64.dll")
    file(REMOVE "${BUNDLE_DIR}/obs-plugins/64bit/graphics-hook64.dll")
endif()

file(GLOB _obs_locales "${BUNDLE_DIR}/data/obs-plugins/*/locale/*.ini")
foreach(_ini ${_obs_locales})
    get_filename_component(_name "${_ini}" NAME)
    if(NOT "${_name}" STREQUAL "en-US.ini" AND NOT "${_name}" STREQUAL "tr-TR.ini")
        file(REMOVE "${_ini}")
    endif()
endforeach()
