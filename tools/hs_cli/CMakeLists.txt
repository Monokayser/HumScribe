add_executable(hs_cli main.cpp)
target_link_libraries(hs_cli PRIVATE hs_core)
target_compile_definitions(hs_cli PRIVATE
    NOMINMAX _CRT_SECURE_NO_WARNINGS
    HS_DEFAULT_ORT_LIBRARY="${HS_ORT_SHARED_LIB}"
    HS_DEFAULT_MODEL_FILE="${HS_MODEL_FILE}")
if(MSVC)
    target_compile_options(hs_cli PRIVATE /W4 /utf-8)
endif()
