# SpecII's changes to the shared engine (engine/gt3r), kept here as patches so GT4 R-Spec builds stay self-contained:
# every patches/engine/*.patch, in name order, onto the pinned engine. A patch already applied (CMake configures more
# than once in one checkout) is recognized and left; one that does not fit the pinned engine stops the configure.
file(GLOB _gt4r_engine_patches "${CMAKE_SOURCE_DIR}/patches/engine/*.patch")
list(SORT _gt4r_engine_patches)
if(NOT _gt4r_engine_patches)
  message(FATAL_ERROR "SpecII's engine patches are missing: ${CMAKE_SOURCE_DIR}/patches/engine")
endif()

# Once the whole set is in, a stamp holds its hash: a later configure (Android configures once per ABI) skips the
# patches, since a patch can no longer be recognized alone once a later one edits next to it.
set(_gt4r_patch_stamp "${GT3R_DIR}/.specii-engine-patches")
set(_gt4r_patch_set "")
foreach(_patch IN LISTS _gt4r_engine_patches)
  file(SHA256 "${_patch}" _hash)
  string(APPEND _gt4r_patch_set "${_hash}\n")
endforeach()
if(EXISTS "${_gt4r_patch_stamp}")
  file(READ "${_gt4r_patch_stamp}" _gt4r_patch_done)
  if(_gt4r_patch_done STREQUAL _gt4r_patch_set)
    set(_gt4r_engine_patches "")
  endif()
endif()

foreach(_patch IN LISTS _gt4r_engine_patches)
  get_filename_component(_name "${_patch}" NAME)
  execute_process(
    COMMAND git apply --reverse --check "${_patch}"
    WORKING_DIRECTORY "${GT3R_DIR}"
    RESULT_VARIABLE _reversed
    OUTPUT_QUIET ERROR_QUIET)
  if(_reversed EQUAL 0)
    continue()
  endif()
  execute_process(
    COMMAND git apply --check "${_patch}"
    WORKING_DIRECTORY "${GT3R_DIR}"
    RESULT_VARIABLE _check
    OUTPUT_QUIET ERROR_VARIABLE _error)
  if(NOT _check EQUAL 0)
    message(FATAL_ERROR "Cannot apply SpecII's engine patch ${_name} to ${GT3R_DIR}: ${_error}")
  endif()
  execute_process(
    COMMAND git apply "${_patch}"
    WORKING_DIRECTORY "${GT3R_DIR}"
    RESULT_VARIABLE _result
    OUTPUT_QUIET ERROR_VARIABLE _error)
  if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Failed to apply SpecII's engine patch ${_name}: ${_error}")
  endif()
  message(STATUS "SpecII engine patch applied: ${_name}")
endforeach()
if(_gt4r_engine_patches)
  file(WRITE "${_gt4r_patch_stamp}" "${_gt4r_patch_set}")
endif()
