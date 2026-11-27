function(gambit_compile_shaders TARGET_NAME)
    cmake_parse_arguments(ARG "" "MANIFEST;SOURCE_DIR;OUTPUT_DIR" "" ${ARGN})

    file(READ "${ARG_MANIFEST}" manifest)
    string(JSON programs GET "${manifest}" programs)
    string(JSON programCount LENGTH "${programs}")
    math(EXPR lastProgram "${programCount} - 1")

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
            list(APPEND inputs "${ARG_SOURCE_DIR}/${file}")
            foreach(ext spv glsl msl)
                list(APPEND byproducts "${ARG_OUTPUT_DIR}/${name}.${stage}.${ext}")
            endforeach()
        endforeach()

        set(json "${ARG_OUTPUT_DIR}/${name}.json")
        add_custom_command(
            OUTPUT "${json}"
            BYPRODUCTS ${byproducts}
            COMMAND $<TARGET_FILE:shaderc>
                --manifest "${ARG_MANIFEST}"
                --source-dir "${ARG_SOURCE_DIR}"
                --out-dir "${ARG_OUTPUT_DIR}"
                --program "${name}"
                --depfile "${ARG_OUTPUT_DIR}/${name}.d"
            DEPENDS shaderc "${ARG_MANIFEST}" ${inputs}
            DEPFILE "${ARG_OUTPUT_DIR}/${name}.d"
            COMMENT "Compiling shader program ${name}"
            VERBATIM
        )
        list(APPEND outputs "${json}")
    endforeach()

    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ARG_MANIFEST}")
    add_custom_target(${TARGET_NAME} ALL DEPENDS ${outputs})
endfunction()
