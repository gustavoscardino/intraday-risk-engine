add_library(risk_engine STATIC
  src/data/input.cpp
  src/data/jump_filter.cpp
  src/data/market_data.cpp
  src/models/caviar.cpp
  src/models/ewma.cpp
  src/models/garch.cpp
  src/backtest.cpp
  src/distributions.cpp
  src/optimize.cpp
  src/replay.cpp
  src/results.cpp
)
target_include_directories(risk_engine PUBLIC include)

if(EMSCRIPTEN)
  add_executable(rcaviar wasm/engine_api.cpp)
  target_link_libraries(rcaviar PRIVATE risk_engine embind)
  target_compile_options(risk_engine PUBLIC -fwasm-exceptions -Wall -Wextra)
  target_link_options(rcaviar PRIVATE
    -fwasm-exceptions -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createEngine
    -sENVIRONMENT=web,worker -sALLOW_MEMORY_GROWTH=1 -sFILESYSTEM=1
  )
  # Link locally so Emscripten embeds only the package filename in the loader.
  add_custom_target(web_engine
    COMMAND ${CMAKE_COMMAND} -E make_directory "${PROJECT_SOURCE_DIR}/site/engine"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different rcaviar.js rcaviar.wasm rcaviar.data
            "${PROJECT_SOURCE_DIR}/site/engine"
    WORKING_DIRECTORY "$<TARGET_FILE_DIR:rcaviar>"
    DEPENDS rcaviar
    VERBATIM
  )
  foreach(dataset synthetic b3_real)
    foreach(file assets.csv prices_15m.csv)
      set(csv "${PROJECT_SOURCE_DIR}/data/${dataset}/${file}")
      target_link_options(rcaviar PRIVATE "SHELL:--preload-file '${csv}@/data/${dataset}/${file}'")
      set_property(TARGET rcaviar APPEND PROPERTY LINK_DEPENDS "${csv}")
    endforeach()
  endforeach()
  return()
endif()

# Embed the UTF-8 manifest in Windows executables. Invoke windres directly
# so paths with spaces work on MinGW.
if(MINGW)
  enable_language(RC)
  set(RCAVIAR_MANIFEST "${CMAKE_CURRENT_BINARY_DIR}/windows_utf8_manifest.o")
  add_custom_command(OUTPUT "${RCAVIAR_MANIFEST}"
    COMMAND ${CMAKE_RC_COMPILER} "${CMAKE_CURRENT_SOURCE_DIR}/apps/windows_utf8.rc" -O coff -o "${RCAVIAR_MANIFEST}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/apps/windows_utf8.rc" VERBATIM)
  set_source_files_properties("${RCAVIAR_MANIFEST}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
endif()

add_executable(realized_caviar apps/replay.cpp)
target_link_libraries(realized_caviar PRIVATE risk_engine)
add_executable(rcaviar_fit apps/fit_series.cpp)
target_link_libraries(rcaviar_fit PRIVATE risk_engine)

add_executable(rcaviar_tests tests/test_main.cpp)
target_link_libraries(rcaviar_tests PRIVATE risk_engine)
add_executable(jump_filter_tests tests/test_jump_filter.cpp)
target_link_libraries(jump_filter_tests PRIVATE risk_engine)

set(native_apps realized_caviar rcaviar_tests rcaviar_fit jump_filter_tests)
if(MINGW)
  foreach(app IN LISTS native_apps)
    target_sources(${app} PRIVATE "${RCAVIAR_MANIFEST}")
    target_link_libraries(${app} PRIVATE -static)
  endforeach()
endif()

foreach(target risk_engine ${native_apps})
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
  endif()
endforeach()

option(RCAVIAR_SANITIZE "Address and undefined behavior sanitizers" OFF)
if(RCAVIAR_SANITIZE AND NOT MSVC)
  foreach(target risk_engine ${native_apps})
    target_compile_options(${target} PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(${target} PUBLIC -fsanitize=address,undefined)
  endforeach()
endif()

add_test(NAME jump_filter_unit_tests COMMAND jump_filter_tests)
add_test(NAME unit_tests COMMAND rcaviar_tests)

set(SHARED_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../data")
foreach(dataset synthetic b3_real)
  if(EXISTS "${SHARED_DATA_DIR}/${dataset}/prices_15m.csv")
    if(dataset STREQUAL "synthetic")
      set(shared_ticker XPET3)
    else()
      set(shared_ticker PETR4)
    endif()
    add_test(NAME shared_${dataset} COMMAND realized_caviar
      --data "${SHARED_DATA_DIR}/${dataset}" --ticker ${shared_ticker}
      --out "${CMAKE_CURRENT_BINARY_DIR}/test_shared_${dataset}")
  endif()
endforeach()
if(EXISTS "${SHARED_DATA_DIR}/synthetic/prices_15m_degraded.csv")
  add_test(NAME shared_degraded COMMAND realized_caviar
    --data "${SHARED_DATA_DIR}/synthetic" --ticker XPET3
    --prices "${SHARED_DATA_DIR}/synthetic/prices_15m_degraded.csv"
    --out "${CMAKE_CURRENT_BINARY_DIR}/test_shared_degraded")
endif()

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME output_contract COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_outputs.py $<TARGET_FILE:realized_caviar> ${SHARED_DATA_DIR})
  execute_process(COMMAND ${Python3_EXECUTABLE} -c "import scipy.optimize"
                  RESULT_VARIABLE RCAVIAR_SCIPY_STATUS OUTPUT_QUIET ERROR_QUIET)
  if(RCAVIAR_SCIPY_STATUS EQUAL 0)
    add_test(NAME scipy_fit_reference COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/tests/reference/crosscheck_scipy.py $<TARGET_FILE:rcaviar_fit>)
  endif()
endif()
