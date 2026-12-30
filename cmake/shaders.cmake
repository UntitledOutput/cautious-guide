include_guard(GLOBAL)

function(engine_compile_shaders TARGET_NAME)
    cmake_parse_arguments(ARG "" "MANIFEST;OUTPUT_DIR" "SOURCE_DIRS" ${ARGN})

    file(READ "${ARG_MANIFEST}" manifest)
    string(JSON programs GET "${manifest}" programs)
    string(JSON programCount LENGTH "${programs}")
    math(EXPR lastProgram "${programCount} - 1")

    set(sourceArgs)
    foreach(dir IN LISTS ARG_SOURCE_DIRS)
        list(APPEND sourceArgs --source-dir "${dir}")
    endforeach()

    # a cross build can't run the shaderc it builds, so it borrows one from a PC build
    if(NINTENDO_SWITCH)
        if(NOT ENGINE_HOST_SHADERC)
            message(FATAL_ERROR "Set ENGINE_HOST_SHADERC to a shaderc built for this computer")
        endif()
        set(compiler "${ENGINE_HOST_SHADERC}")
        set(compilerDepends "${ENGINE_HOST_SHADERC}")
        set(compilerArgs --uam "${NX_UAM_EXE}")
        set(extensions glsl dksh)
    else()
        set(compiler $<TARGET_FILE:shaderc>)
        set(compilerDepends shaderc)
        set(compilerArgs)
        set(extensions spv glsl msl)
    endif()

    set(outputs)
    foreach(i RANGE ${lastProgram})
        string(JSON name MEMBER "${programs}" ${i})
        string(JSON stages GET "${programs}" "${name}")
        string(JSON stageCount LENGTH "${stages}")
        math(EXPR lastStage "${stageCount} - 1")

        set(inputs)
        set(byproducts)
        foreach(s RANGE ${lastStage})
            string(JSON stage MEMBER "${stages}" ${s})
            string(JSON file GET "${stages}" "${stage}")
            set(found "")
            foreach(dir IN LISTS ARG_SOURCE_DIRS)
                if(NOT found AND EXISTS "${dir}/${file}")
                    set(found "${dir}/${file}")
                endif()
            endforeach()
            if(NOT found)
                message(FATAL_ERROR "shader ${file} for program ${name} isn't in any of: ${ARG_SOURCE_DIRS}")
            endif()
            list(APPEND inputs "${found}")
            foreach(ext IN LISTS extensions)
                list(APPEND byproducts "${ARG_OUTPUT_DIR}/${name}.${stage}.${ext}")
            endforeach()
        endforeach()

        set(json "${ARG_OUTPUT_DIR}/${name}.json")
        add_custom_command(
            OUTPUT "${json}"
            BYPRODUCTS ${byproducts}
            COMMAND "${compiler}"
                ${compilerArgs}
                --manifest "${ARG_MANIFEST}"
                ${sourceArgs}
                --out-dir "${ARG_OUTPUT_DIR}"
                --program "${name}"
                --depfile "${ARG_OUTPUT_DIR}/${name}.d"
            DEPENDS ${compilerDepends} "${ARG_MANIFEST}" ${inputs}
            DEPFILE "${ARG_OUTPUT_DIR}/${name}.d"
            COMMENT "Compiling shader program ${name}"
            VERBATIM
        )
        list(APPEND outputs "${json}")
    endforeach()

    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ARG_MANIFEST}")
    add_custom_target(${TARGET_NAME} ALL DEPENDS ${outputs})
endfunction()
