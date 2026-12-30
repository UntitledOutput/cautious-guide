# libcurl from the switch-curl package, with the static libraries it leans on
if(NOT TARGET CURL::libcurl)
    find_path(CURL_INCLUDE_DIR curl/curl.h REQUIRED)
    find_library(CURL_LIBRARY curl REQUIRED)
    find_library(MBEDTLS_LIBRARY mbedtls REQUIRED)
    find_library(MBEDX509_LIBRARY mbedx509 REQUIRED)
    find_library(MBEDCRYPTO_LIBRARY mbedcrypto REQUIRED)
    find_library(CURL_ZLIB_LIBRARY z REQUIRED)

    add_library(CURL::libcurl STATIC IMPORTED GLOBAL)
    set_target_properties(CURL::libcurl PROPERTIES
        IMPORTED_LOCATION "${CURL_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${CURL_INCLUDE_DIR}"
        INTERFACE_COMPILE_DEFINITIONS CURL_STATICLIB
        INTERFACE_LINK_LIBRARIES
            "${MBEDTLS_LIBRARY};${MBEDX509_LIBRARY};${MBEDCRYPTO_LIBRARY};${CURL_ZLIB_LIBRARY}"
    )
endif()
set(CURL_FOUND TRUE)
