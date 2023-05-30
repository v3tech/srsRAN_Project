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

#include "radio_yunsdr_device_type.h"
#include "radio_yunsdr_exception_handler.h"
#include "radio_yunsdr_rx_stream.h"
#include "radio_yunsdr_tx_stream.h"
#include "srsran/radio/radio_session.h"
#include "srsran/srslog/srslog.h"
#include <thread>
#include <regex>

#include <yunsdr_api_ss.h>

static double _to_MHz(double value_Hz)
{
  return value_Hz * 1e-6;
}

static std::vector<std::string> split(const std::string& input, const std::string& regex)
{
  std::regex re(regex);
  std::sregex_token_iterator
      first{input.begin(), input.end(), re, -1},
      last;
  return {first, last};
}


namespace srsran {

class radio_yunsdr_device : public yunsdr_exception_handler
{
public:
  radio_yunsdr_device() : logger(srslog::fetch_basic_logger("RF")) {}

  bool is_valid() const { return yunsdr != nullptr; }

  bool yunsdr_make(const std::string& device_address)
  {
    // Destroy any previous yunsdr instance
    yunsdr = nullptr;

    // Parse args into dictionary.
    std::map<std::string, std::string> m;
    auto n = split(device_address, ";");
    for(auto const& p: n) {
      auto a = split(p, "=");
      m.emplace(a[0], a[1]);
    }

    std::string device_addr;
    for(auto const& p: m) {
        fmt::println("{}: {}\n", p.first.c_str(), p.second.c_str());
      if(p.first == "dev")
          device_addr = p.second;
      if(p.first == "auxdac1")
          auxdac1 = atoi((p.second).c_str());
      if(p.first == "rx_ant" && p.second == "trx") {
          rx_ant = false;
      }else
          rx_ant = true;
      if(p.first == "pa" && p.second == "enabled")
          pa = true;
      else
          pa = false;
    }

    fmt::print("Making YunSDR object with args '{}'\n", device_addr);

    return safe_execution([this, &device_addr]() { yunsdr = yunsdr_open_device(device_addr.c_str()); });
  }
  bool is_connection_valid()
  {
    return true;
  }

  radio_yunsdr_device_type get_type()
  {
    std::string model_name;
    safe_execution([this, &model_name]() {
            uint32_t model = 0;
            yunsdr_get_model_version(yunsdr, &model);
            model &= 0xffff;
            model_name = (model > 4000 ? "IQX" : "Y") + std::to_string(model);
            });
    type = radio_yunsdr_device_type(model_name);

    return type;
  }

  bool get_time_now(uint64_t& timestamp)
  {
    //return safe_execution([this, &timestamp]() { yunsdr_read_timestamp(yunsdr, 0, &timestamp); });
    timestamp = 0;
    return true;
  }

  bool set_sync_source(const radio_configuration::clock_sources& config)
  {
    // Convert clock source to string.
    std::string clock_src;
    switch (config.clock) {
      case radio_configuration::clock_sources::source::DEFAULT:
      case radio_configuration::clock_sources::source::INTERNAL:
        clock_src = "internal";
        safe_execution([this]() { yunsdr_set_ref_clock(yunsdr, 0, INTERNAL_REFERENCE); });
        break;
      case radio_configuration::clock_sources::source::EXTERNAL:
        safe_execution([this]() { yunsdr_set_ref_clock(yunsdr, 0, EXTERNAL_REFERENCE); });
        clock_src = "external";
        break;
      case radio_configuration::clock_sources::source::GPSDO:
        // TODO: gpsdo clock_src
        safe_execution([this]() { yunsdr_set_ref_clock(yunsdr, 0, INTERNAL_REFERENCE); });
        clock_src = "gpsdo";
        break;
    }

    // Convert sync source to string.
    std::string sync_src;
    switch (config.sync) {
      case radio_configuration::clock_sources::source::DEFAULT:
      case radio_configuration::clock_sources::source::INTERNAL:
        sync_src = "internal";
        safe_execution([this]() { yunsdr_set_pps_select(yunsdr, 0, PPS_INTERNAL_EN); });
        break;
      case radio_configuration::clock_sources::source::EXTERNAL:
        safe_execution([this]() { yunsdr_set_pps_select(yunsdr, 0, PPS_EXTERNAL_EN); });
        sync_src = "external";
        break;
      case radio_configuration::clock_sources::source::GPSDO:
        safe_execution([this]() { yunsdr_set_pps_select(yunsdr, 0, PPS_GPS_EN); });
        sync_src = "gpsdo";
        break;
    }

    logger.debug("Setting PPS source to '{}' and clock source to '{}'.", sync_src, clock_src);
    safe_execution([this]() {
      yunsdr_set_auxdac1(yunsdr, 0, auxdac1);
      if (rx_ant) {
        yunsdr_set_rx_ant_enable(yunsdr, 0, 1);
        yunsdr_set_duplex_select(yunsdr, 0, (DUPLEX_SELECT)1/* FDD */);
      } else {
        yunsdr_set_rx_ant_enable(yunsdr, 0, 0);
        yunsdr_set_duplex_select(yunsdr, 0, (DUPLEX_SELECT)0/* TDD */);
        yunsdr_set_trxsw_fpga_enable(yunsdr, 0, 1);
      }
      if (pa) {
        yunsdr_set_rx_ant_enable(yunsdr, 0, 0);
        yunsdr_set_duplex_select(yunsdr, 0, (DUPLEX_SELECT)1/* FDD */);
        yunsdr_set_trxsw_fpga_enable(yunsdr, 0, 1);
      }

      yunsdr_enable_timestamp(yunsdr, 0, 0);
      std::this_thread::sleep_for(std::chrono::milliseconds(2000));
      yunsdr_enable_timestamp(yunsdr, 0, 1);
    });

    return true;
  }
  bool set_rx_rate(double& actual_rate, double rate)
  {
    logger.debug("Setting Rx Rate to {} MHz.", _to_MHz(rate));

    return safe_execution([this, &actual_rate, rate]() {
      yunsdr_set_rx_sampling_freq(yunsdr, 0, (uint32_t)rate);
      yunsdr_set_rx_sampling_freq(yunsdr, 1, (uint32_t)rate);
      yunsdr_set_rx_rf_bandwidth(yunsdr, 0, (uint32_t)rate/1.536);
      std::this_thread::sleep_for(std::chrono::milliseconds(100));

      uint32_t rate_hz = 0;
      yunsdr_get_tx_sampling_freq(yunsdr, 0, &rate_hz);
      actual_rate = (double)rate_hz;
    });
  }
  bool set_tx_rate(double& actual_rate, double rate)
  {
    logger.debug("Setting Tx Rate to {} MHz.", _to_MHz(rate));

    return safe_execution([this, &actual_rate, rate]() {
      yunsdr_set_tx_sampling_freq(yunsdr, 0, (uint32_t)rate);
      yunsdr_set_tx_sampling_freq(yunsdr, 1, (uint32_t)rate);
      yunsdr_set_tx_rf_bandwidth(yunsdr, 0, (uint32_t)rate/1.536);
      std::this_thread::sleep_for(std::chrono::milliseconds(100));

      uint32_t rate_hz = 0;
      yunsdr_get_tx_sampling_freq(yunsdr, 0, &rate_hz);
      actual_rate = (double)rate_hz;
    });
  }
  std::unique_ptr<radio_yunsdr_tx_stream> create_tx_stream(task_executor&                                    async_executor,
                                                           radio_notification_handler&                       notifier,
                                                           const radio_yunsdr_tx_stream::stream_description& description)
  {
    std::unique_ptr<radio_yunsdr_tx_stream> stream =
        std::make_unique<radio_yunsdr_tx_stream>(yunsdr, description, async_executor, notifier);

    if (stream->is_successful()) {
      return stream;
    }

    return nullptr;
  }
  std::unique_ptr<radio_yunsdr_rx_stream> create_rx_stream(radio_notification_handler&                    notifier,
                                                        const radio_yunsdr_rx_stream::stream_description& description)
  {
    std::unique_ptr<radio_yunsdr_rx_stream> stream = std::make_unique<radio_yunsdr_rx_stream>(yunsdr, description, notifier);

    if (stream->is_successful()) {
      return stream;
    }

    fmt::println("Error: failed to create receive stream {}. {}.", description.id, stream->get_error_message().c_str());
    return nullptr;
  }
  bool set_tx_gain(unsigned ch, double gain)
  {
    logger.debug("Setting channel {} Tx gain to {:.2f} dB.", ch, gain);

    return safe_execution([this, ch, gain]() {
      switch (ch) {
      case 3:
        yunsdr_set_tx2_attenuation(yunsdr, 1, (90 - gain) * 1000);
        break;
      case 2:
        yunsdr_set_tx1_attenuation(yunsdr, 1, (90 - gain) * 1000);
        break;
      case 1:
        yunsdr_set_tx2_attenuation(yunsdr, 0, (90 - gain) * 1000);
        break;
      case 0:
      default:
        yunsdr_set_tx1_attenuation(yunsdr, 0, (90 - gain) * 1000);
        break;
      }
    });
  }
  bool set_rx_gain(size_t ch, double gain)
  {
    logger.debug("Setting channel {} Rx gain to {:.2f} dB.", ch, gain);

    return safe_execution([this, ch, gain]() {
      switch (ch) {
      case 3:
        yunsdr_set_rx2_rf_gain(yunsdr, 1, gain);
        break;
      case 2:
        yunsdr_set_rx1_rf_gain(yunsdr, 1, gain);
        break;
      case 1:
        yunsdr_set_rx2_rf_gain(yunsdr, 0, gain);
        break;
      case 0:
      default:
        yunsdr_set_rx1_rf_gain(yunsdr, 0, gain);
        break;
      }
    });
  }
  bool set_tx_freq(uint32_t ch, const radio_configuration::lo_frequency& config)
  {
    logger.debug("Setting channel {} Tx frequency to {} MHz.", ch, _to_MHz(config.center_frequency_Hz));

    return safe_execution([this, ch, &config]() {
      switch (ch) {
      case 3:
      case 2:
        yunsdr_set_tx_lo_freq(yunsdr, 1, config.center_frequency_Hz);
        break;
      case 1:
      case 0:
      default:
        yunsdr_set_tx_lo_freq(yunsdr, 0, config.center_frequency_Hz);
        break;
      }
    });
  }
  bool set_rx_freq(uint32_t ch, const radio_configuration::lo_frequency& config)
  {
    logger.debug("Setting channel {} Rx frequency to {} MHz.", ch, _to_MHz(config.center_frequency_Hz));

    return safe_execution([this, ch, &config]() {
      switch (ch) {
      case 3:
      case 2:
        yunsdr_set_rx_lo_freq(yunsdr, 1, config.center_frequency_Hz);
        break;
      case 1:
      case 0:
      default:
        yunsdr_set_rx_lo_freq(yunsdr, 0, config.center_frequency_Hz);
        break;
      }
    });
  }

private:
  bool                        rx_ant;
  bool                        pa;
  uint32_t                    auxdac1 = 1620;
  YUNSDR_DESCRIPTOR           *yunsdr = nullptr;
  radio_yunsdr_device_type    type = radio_yunsdr_device_type::types::UNKNOWN;
  srslog::basic_logger&       logger;
};

} // namespace srsran
