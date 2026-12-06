file(GLOB DOOM_SRCS "src/*.c")

idf_component_register(
    SRCS ${DOOM_SRCS}
    INCLUDE_DIRS "src"
    REQUIRES freertos esp_timer spi_flash esp_partition
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE VERSION=0.3.2)

target_compile_options(${COMPONENT_LIB} PRIVATE
    -O3
    -Wno-unused-variable
    -Wno-unused-but-set-variable
    -Wno-maybe-uninitialized
    -Wno-char-subscripts
    -Wno-pointer-sign
    -Wno-implicit-fallthrough
    -Wno-format-truncation
    -Wno-stringop-overflow
    -Wno-strict-aliasing
    -Wno-discarded-qualifiers
    -Wno-incompatible-pointer-types
    -Wno-sign-compare
    -Wno-unused-function
    -Wno-parentheses
    -Wno-misleading-indentation
    -Wno-address
    -Wno-array-bounds
    -Wno-dangling-pointer
    -Wno-format
    -Wno-format-overflow
    -Wno-missing-field-initializers
    -Wno-unused-but-set-parameter
    -Wno-error=extra
)
