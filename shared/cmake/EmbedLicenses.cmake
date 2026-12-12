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

# Embeds third_party_licenses/ as one archive, which the product unpacks to its
# licenses folder. Both the launcher and the installer include this.

function(tuxblox_embed_licenses target licensesDir)
    set(generated "${CMAKE_BINARY_DIR}/generated")
    set(archive "${generated}/licenses.tar.gz")
    set(header "${generated}/licenses_tar_gz.h")
    file(MAKE_DIRECTORY ${generated})

    file(GLOB_RECURSE notices CONFIGURE_DEPENDS "${licensesDir}/*")
    if(notices STREQUAL "")
        message(FATAL_ERROR "no licence notices under ${licensesDir}")
    endif()

    add_custom_command(
        OUTPUT ${header}
        COMMAND ${CMAKE_COMMAND} -E env python3
                "${TUXBLOX_PACK_LICENSES}"
                --source "${licensesDir}" --output ${archive}
        COMMAND ${CMAKE_COMMAND} -DINPUT=${archive} -DOUTPUT=${header}
                -DSYMBOL=kLicensesTarGz
                -P ${CMAKE_SOURCE_DIR}/cmake/BinToHeader.cmake
        DEPENDS ${notices} "${TUXBLOX_PACK_LICENSES}"
        COMMENT "Packing the third-party licence notices"
        VERBATIM
    )

    add_custom_target(generate_licenses_header DEPENDS ${header})
    add_dependencies(${target} generate_licenses_header)
    target_include_directories(${target} PRIVATE ${generated})
endfunction()
