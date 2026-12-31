add_library(refract_loader STATIC
    src/loader.cpp
    src/headers.cpp
    src/structured.cpp
    src/adapters/format_client.cpp)
add_library(Refract::Loader ALIAS refract_loader)
target_compile_features(refract_loader PUBLIC cxx_std_17)
target_include_directories(refract_loader PUBLIC include)
target_compile_options(refract_loader PRIVATE /W4 /permissive- /utf-8)
target_link_libraries(refract_loader PUBLIC Refract::Image)
