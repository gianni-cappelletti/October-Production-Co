add_library(octocrunch-test-support STATIC
  DiscreteReference.cpp
  DrWav.cpp
)

target_include_directories(octocrunch-test-support
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/tests/support
  SYSTEM PRIVATE
    ${CMAKE_SOURCE_DIR}/third_party
)

target_compile_definitions(octocrunch-test-support
  PUBLIC
    TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data"
  PRIVATE
    OCTOCRUNCH_MODEL_PATH="${CMAKE_SOURCE_DIR}/plugins/octocrunch/model/OctoCrunch.nam"
)

target_link_libraries(octocrunch-test-support
  PUBLIC
    octocrunch-core
    octob-nam
)
