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

# The launcher's palette, embedded so the installer wears the same look without a file beside it.

if(NOT DEFINED TUXBLOX_ASSETS)
    set(TUXBLOX_ASSETS "${CMAKE_SOURCE_DIR}/../assets")
endif()
set(THEME_CSS_SRC "${TUXBLOX_ASSETS}/css/theme-tokens.css")
set(GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
set(THEME_HEADER_PATH "${GENERATED_DIR}/asset_theme_tokens.h")

file(MAKE_DIRECTORY ${GENERATED_DIR})

add_custom_command(
    OUTPUT ${THEME_HEADER_PATH}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${THEME_CSS_SRC} -DOUTPUT=${THEME_HEADER_PATH}
            -DSYMBOL=kAssetThemeTokens
            -P ${CMAKE_SOURCE_DIR}/cmake/BinToHeader.cmake
    DEPENDS ${THEME_CSS_SRC}
    COMMENT "Embedding theme-tokens.css"
    VERBATIM
)

add_custom_target(generate_theme_header DEPENDS ${THEME_HEADER_PATH})
