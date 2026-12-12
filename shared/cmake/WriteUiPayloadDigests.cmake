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

if(NOT DEFINED STACK OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "WriteUiPayloadDigests.cmake requires -DSTACK and -DOUTPUT")
endif()

file(SHA256 "${STACK}" StackDigest)
set(UiDigest "")
if(UI_BINARY AND EXISTS "${UI_BINARY}")
    file(SHA256 "${UI_BINARY}" UiDigest)
endif()

file(WRITE "${OUTPUT}" "#pragma once\n\n")
file(APPEND "${OUTPUT}" "#define TUXBLOX_UI_STACK_SHA256 \"${StackDigest}\"\n")
file(APPEND "${OUTPUT}" "#define TUXBLOX_UI_BINARY_SHA256 \"${UiDigest}\"\n")
