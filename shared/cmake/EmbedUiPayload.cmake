# TuxBlox - Linux Compatibility Layer for the Roblox Engine
# Copyright (C) 2026 TuxBlox Developers
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.

if(NOT TUXBLOX_UI_STACK_TAR)
    set(TUXBLOX_UI_STACK_TAR "${CMAKE_SOURCE_DIR}/../build/.artifacts/ui/ui-stack-x86_64.tar.zst")
endif()
if(NOT EXISTS "${TUXBLOX_UI_STACK_TAR}")
    message(FATAL_ERROR "${TUXBLOX_UI_STACK_TAR} is missing. Run `make installer` from the repository root.")
endif()

set(PAYLOAD_DIR "${CMAKE_BINARY_DIR}/payload")
file(MAKE_DIRECTORY ${PAYLOAD_DIR})

set(PAYLOAD_OBJCOPY "${CMAKE_OBJCOPY}")
if(NOT PAYLOAD_OBJCOPY)
    set(PAYLOAD_OBJCOPY objcopy)
endif()
# without the note the linker wants an executable stack
set(PAYLOAD_SECTION "--rename-section" ".data=.rodata,alloc,load,readonly,data,contents"
    "--add-section" ".note.GNU-stack=/dev/null"
    "--set-section-flags" ".note.GNU-stack=contents,readonly")

add_custom_command(
    OUTPUT ${PAYLOAD_DIR}/ui_stack.o
    COMMAND ${CMAKE_COMMAND} -E copy ${TUXBLOX_UI_STACK_TAR} ${PAYLOAD_DIR}/ui_stack
    COMMAND ${PAYLOAD_OBJCOPY} -I binary -O elf64-x86-64 ${PAYLOAD_SECTION} ui_stack ui_stack.o
    WORKING_DIRECTORY ${PAYLOAD_DIR}
    DEPENDS ${TUXBLOX_UI_STACK_TAR}
    COMMENT "Embedding the interface libraries"
    VERBATIM
)
set(PAYLOAD_OBJECTS ${PAYLOAD_DIR}/ui_stack.o)
set(PAYLOAD_UI_BINARY "")

if(TARGET ${PAYLOAD_SECOND_TARGET})
    # packed, or it adds 9MB to every published copy
    add_custom_command(
        OUTPUT ${PAYLOAD_DIR}/ui_binary.o
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:${PAYLOAD_SECOND_TARGET}> ${PAYLOAD_DIR}/$<TARGET_FILE_NAME:${PAYLOAD_SECOND_TARGET}>
        COMMAND tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner --mode=0755
                -czf ui_binary $<TARGET_FILE_NAME:${PAYLOAD_SECOND_TARGET}>
        COMMAND ${PAYLOAD_OBJCOPY} -I binary -O elf64-x86-64 ${PAYLOAD_SECTION} ui_binary ui_binary.o
        WORKING_DIRECTORY ${PAYLOAD_DIR}
        DEPENDS ${PAYLOAD_SECOND_TARGET}
        COMMENT "Embedding the interface program"
        VERBATIM
    )
    list(APPEND PAYLOAD_OBJECTS ${PAYLOAD_DIR}/ui_binary.o)
    set(PAYLOAD_UI_BINARY ${PAYLOAD_DIR}/ui_binary)
endif()

set(PAYLOAD_DIGEST_HEADER ${CMAKE_BINARY_DIR}/generated/ui_payload_digests.h)
add_custom_command(
    OUTPUT ${PAYLOAD_DIGEST_HEADER}
    COMMAND ${CMAKE_COMMAND} -DSTACK=${PAYLOAD_DIR}/ui_stack -DUI_BINARY=${PAYLOAD_UI_BINARY}
            -DOUTPUT=${PAYLOAD_DIGEST_HEADER}
            -P ${CMAKE_CURRENT_LIST_DIR}/WriteUiPayloadDigests.cmake
    DEPENDS ${PAYLOAD_OBJECTS}
    COMMENT "Recording the interface payload checksums"
    VERBATIM
)
add_custom_target(generate_ui_payload_digests DEPENDS ${PAYLOAD_DIGEST_HEADER})

set_source_files_properties(${PAYLOAD_OBJECTS} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
target_sources(${PAYLOAD_TARGET} PRIVATE ${TUXBLOX_UI_PAYLOAD_SRC}/ui_payload_embedded.cpp ${PAYLOAD_OBJECTS})
target_compile_definitions(${PAYLOAD_TARGET} PRIVATE TUXBLOX_HAS_UI_PAYLOAD)
add_dependencies(${PAYLOAD_TARGET} generate_ui_payload_digests)
if(TARGET ${PAYLOAD_SECOND_TARGET})
    target_compile_definitions(${PAYLOAD_TARGET} PRIVATE TUXBLOX_HAS_UI_BINARY)
endif()
