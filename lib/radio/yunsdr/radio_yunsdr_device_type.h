/*
 *
 * Copyright 2021-2025 Software Radio Systems Limited
 *
 * This file is part of srsRAN.
 *
 * srsRAN is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of
 * the License, or (at your option) any later version.
 *
 * srsRAN is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * A copy of the GNU Affero General Public License can be found in
 * the LICENSE file in the top-level directory of this distribution
 * and at http://www.gnu.org/licenses/.
 *
 */

#pragma once

#include <string>

namespace srsran {

class radio_yunsdr_device_type
{
public:
  enum class types {
    /// The device is not registered.
    UNKNOWN = 0,
    /// Y3x0 series models: Y380 and Y390.
    Y3x0,
    /// Y5x0 series models: Y550 and Y590.
    Y5x0,
    /// Y7x0 series models: Y780 and Y790.
    Y7x0,
    /// IQX7x00 series models: IQX7100, IQX7200 and IQX7400.
    IQX7x00,
  };

  radio_yunsdr_device_type() = default;
  radio_yunsdr_device_type(types type_) : type(type_) {}
  radio_yunsdr_device_type(std::string model)
  {
    for (char& c : model) {
      c = std::toupper(c);
    }

    if (model.find("Y3") != std::string::npos) {
      type = types::Y3x0;
    } else if (model.find("Y5") != std::string::npos) {
      type = types::Y5x0;
    } else if (model.find("Y7") != std::string::npos) {
      type = types::Y7x0;
    } else if (model.find("IQX7") != std::string::npos) {
      type = types::IQX7x00;
    } else {
      type = types::UNKNOWN;
    }
  }
  std::string to_string()
  {
    switch (type) {
      case types::Y3x0:
        return "YunSDR_Y3x0";
      case types::Y5x0:
        return "YunSDR_Y5x0";
      case types::Y7x0:
        return "YunSDR_Y7x0";
      case types::IQX7x00:
        return "YunSDR_IQX7x00";
      case types::UNKNOWN:
      default:
        return "YunSDR_unknown";
    }
  }
  bool operator==(const radio_yunsdr_device_type& other) const { return type == other.type; }
  bool operator==(const types& other) const { return type == other; }
       operator const types&() { return type; }

private:
  types type = types::UNKNOWN;
};
} // namespace srsran
