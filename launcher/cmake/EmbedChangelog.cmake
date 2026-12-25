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

# Embeds the release notes into the launcher binary, so What's new needs no file beside it.

set(TUXBLOX_CHANGELOG_PATH "${CMAKE_SOURCE_DIR}/../CHANGELOG.md")
set(GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
set(TUXBLOX_CHANGELOG_HEADER_PATH "${GENERATED_DIR}/tuxblox_changelog_md.h")

file(MAKE_DIRECTORY ${GENERATED_DIR})

# A release carries notes and staging refuses one without them; a source tree need not, and still builds.
if(NOT EXISTS ${TUXBLOX_CHANGELOG_PATH})
    set(TUXBLOX_CHANGELOG_PATH "${GENERATED_DIR}/absent_changelog.md")
    file(WRITE ${TUXBLOX_CHANGELOG_PATH} "\n")
endif()

add_custom_command(
    OUTPUT ${TUXBLOX_CHANGELOG_HEADER_PATH}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${TUXBLOX_CHANGELOG_PATH} -DOUTPUT=${TUXBLOX_CHANGELOG_HEADER_PATH}
            -DSYMBOL=kTuxBloxChangelogMd
            -P ${CMAKE_SOURCE_DIR}/cmake/BinToHeader.cmake
    DEPENDS ${TUXBLOX_CHANGELOG_PATH}
    COMMENT "Embedding the release notes"
    VERBATIM
)

add_custom_target(generate_changelog_header DEPENDS ${TUXBLOX_CHANGELOG_HEADER_PATH})
