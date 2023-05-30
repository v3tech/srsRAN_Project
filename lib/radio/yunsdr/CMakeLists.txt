#
# Copyright 2021-2025 Software Radio Systems Limited
#
# This file is part of srsRAN
#
# srsRAN is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as
# published by the Free Software Foundation, either version 3 of
# the License, or (at your option) any later version.
#
# srsRAN is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU Affero General Public License for more details.
#
# A copy of the GNU Affero General Public License can be found in
# the LICENSE file in the top-level directory of this distribution
# and at http://www.gnu.org/licenses/.
#

set(SOURCES_YUNSDR
        radio_config_yunsdr_validator.cpp
        radio_yunsdr_impl.cpp
        radio_yunsdr_rx_stream.cpp
        radio_yunsdr_tx_stream.cpp)
add_library(srsran_radio_yunsdr STATIC ${SOURCES_YUNSDR})

target_link_libraries(srsran_radio_yunsdr ${YUNSDR_LIBRARIES} fmt srslog)

add_to_exported_libs(srsran_radio_yunsdr)
