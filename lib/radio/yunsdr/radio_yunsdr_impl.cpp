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

#include "radio_yunsdr_impl.h"
#include "radio_yunsdr_device.h"

using namespace srsran;

bool radio_session_yunsdr_impl::set_time_to_gps_time()
{
  return true;
}

bool radio_session_yunsdr_impl::wait_sensor_locked(const std::string& sensor_name, bool is_mboard, int timeout)
{

  std::this_thread::sleep_for(std::chrono::milliseconds(10));

  return true;
}

bool radio_session_yunsdr_impl::set_tx_gain_unprotected(unsigned port_idx, double gain_dB)
{
  if (port_idx >= tx_port_map.size()) {
    fmt::print(
        "Error: transmit port index ({}) exceeds the number of ports ({}).\n", port_idx, (int)tx_port_map.size());
    return false;
  }

  // Setup gain.
  if (!device.set_tx_gain(port_idx, gain_dB)) {
    fmt::print("Error: setting gain for transmitter {}. {}\n", port_idx, device.get_error_message());
  }

  return true;
}

bool radio_session_yunsdr_impl::set_rx_gain_unprotected(unsigned port_idx, double gain_dB)
{
  if (port_idx >= rx_port_map.size()) {
    fmt::print("Error: receive port index ({}) exceeds the number of ports ({}).\n", port_idx, (int)rx_port_map.size());
    return false;
  }

  // Setup gain.
  if (!device.set_rx_gain(port_idx, gain_dB)) {
    fmt::print("Error: setting gain for receiver {}. {}\n", port_idx, device.get_error_message());
    return false;
  }

  return true;
}

bool radio_session_yunsdr_impl::set_tx_freq(unsigned port_idx, radio_configuration::lo_frequency frequency)
{
  if (port_idx >= tx_port_map.size()) {
    fmt::print(
        "Error: transmit port index ({}) exceeds the number of ports ({}).\n", port_idx, (int)tx_port_map.size());
    return false;
  }

  // Setup frequency.
  if (!device.set_tx_freq(port_idx, frequency)) {
    fmt::print("Error: setting frequency for transmitter {}. {}\n", port_idx, device.get_error_message());
    return false;
  }

  return true;
}

bool radio_session_yunsdr_impl::set_rx_freq(unsigned port_idx, radio_configuration::lo_frequency frequency)
{
  if (port_idx >= rx_port_map.size()) {
    fmt::print("Error: receive port index ({}) exceeds the number of ports ({}).\n", port_idx, (int)tx_port_map.size());
    return false;
  }

  // Setup frequency.
  if (!device.set_rx_freq(port_idx, frequency)) {
    fmt::print("Error: setting frequency for receiver {}. {}.\n", port_idx, device.get_error_message());
    return false;
  }

  return true;
}

bool radio_session_yunsdr_impl::start_rx_stream(baseband_gateway_timestamp init_time)
{
  // Prevent multiple threads from starting streams simultaneously.
  std::unique_lock<std::mutex> lock(stream_start_mutex);

  if (!stream_start_required) {
    return true;
  }

  // Flag stream start is no longer required.
  stream_start_required = false;

  // Issue all streams to start.
  for (auto& bb_gateway : bb_gateways) {
    if (!bb_gateway->get_rx_stream().start()) {
      return false;
    }
  }

  return true;
}

radio_session_yunsdr_impl::radio_session_yunsdr_impl(const radio_configuration::radio& radio_config,
                                               task_executor&                    async_executor_,
                                               radio_notification_handler&       notifier_) :
  actual_sampling_rate_Hz(0.0), async_executor(async_executor_), notifier(notifier_)
{
  unsigned total_rx_channel_count = 0;
  for (const radio_configuration::stream& stream_config : radio_config.rx_streams) {
    total_rx_channel_count += stream_config.channels.size();
  }

  unsigned total_tx_channel_count = 0;
  for (const radio_configuration::stream& stream_config : radio_config.tx_streams) {
    total_tx_channel_count += stream_config.channels.size();
  }

  // Open device.
  if (!device.yunsdr_make(radio_config.args)) {
    fmt::print("Failed to open device with address '{}': {}\n", radio_config.args, device.get_error_message());
    return;
  }

  // Validate YUNSDR connection.
  if (!device.is_connection_valid()) {
    return;
  }

  fmt::print("Using sdr device: {}\n", device.get_type().to_string());

  // Set sync source.
  if (!device.set_sync_source(radio_config.clock)) {
    fmt::print("Error: couldn't set sync source: {}\n", device.get_error_message());
    return;
  }

  // Set Tx rate.
  double actual_tx_rate_Hz = 0.0;
  if (!device.set_tx_rate(actual_tx_rate_Hz, radio_config.sampling_rate_Hz)) {
    fmt::print("Error: setting Tx sampling rate. {}\n", device.get_error_message());
    return;
  }
  srsran_assert(std::isnormal(actual_tx_rate_Hz), "Actual transmit sampling rate is invalid.");

  // Set Rx rate.
  double actual_rx_rate_Hz = 0.0;
  if (!device.set_rx_rate(actual_rx_rate_Hz, radio_config.sampling_rate_Hz)) {
    fmt::print("Error: setting Rx sampling rate. {}\n", device.get_error_message());
    return;
  }
  srsran_assert(std::isnormal(actual_rx_rate_Hz), "Actual receive sampling rate is invalid.");

  // Overwrite actual.
  actual_sampling_rate_Hz = actual_rx_rate_Hz;

  // Lists of stream descriptions.
  std::vector<radio_yunsdr_tx_stream::stream_description> tx_stream_description_list;
  std::vector<radio_yunsdr_rx_stream::stream_description> rx_stream_description_list;

  radio_configuration::over_the_wire_format otw_format = radio_config.otw_format;

  // For each transmit stream, create stream and configure RF ports.
  for (unsigned stream_idx = 0; stream_idx != radio_config.tx_streams.size(); ++stream_idx) {
    // Select stream.
    const radio_configuration::stream& stream = radio_config.tx_streams[stream_idx];

    // Prepare stream description.
    radio_yunsdr_tx_stream::stream_description stream_description = {};
    stream_description.id                                      = stream_idx;
    stream_description.otw_format                              = otw_format;
    stream_description.srate_hz                                = actual_tx_rate_Hz;
    stream_description.args                                    = stream.args;

    // Setup ports.
    for (unsigned channel_idx = 0; channel_idx != stream.channels.size(); ++channel_idx) {
      // Select the port index.
      unsigned port_idx = tx_port_map.size();

      // Set channel port.
      stream_description.ports.emplace_back(port_idx);

      // Save the stream and channel indexes for the port.
      tx_port_map.emplace_back(port_to_stream_channel(stream_idx, channel_idx));
    }

    // Setup port.
    for (unsigned channel_idx = 0; channel_idx != stream.channels.size(); ++channel_idx) {
      // Get the port index.
      unsigned port_idx = stream_description.ports[channel_idx];

      // Extract port configuration.
      const radio_configuration::channel& channel = stream.channels[channel_idx];

      // Setup gain.
      set_tx_gain_unprotected(port_idx, channel.gain_dB);

      // Setup frequency.
      if (!set_tx_freq(port_idx, channel.freq)) {
        return;
      }

      // Inform about ignored argument.
      if (!channel.args.empty()) {
        fmt::print("Warning: transmitter {} unused args.\n", port_idx);
      }
    }

    // Add stream description to the list.
    tx_stream_description_list.emplace_back(stream_description);
  }

  // For each receive stream, create stream and configure RF ports.
  for (unsigned stream_idx = 0; stream_idx != radio_config.rx_streams.size(); ++stream_idx) {
    // Select stream.
    const radio_configuration::stream& stream = radio_config.rx_streams[stream_idx];

    // Prepare stream description.
    radio_yunsdr_rx_stream::stream_description stream_description = {};
    stream_description.id                                      = stream_idx;
    stream_description.otw_format                              = otw_format;
    stream_description.srate_Hz                                = actual_rx_rate_Hz;
    stream_description.args                                    = stream.args;

    // Setup ports.
    for (unsigned channel_idx = 0; channel_idx != stream.channels.size(); ++channel_idx) {
      // Select the port index.
      unsigned port_idx = rx_port_map.size();

      // Set channel port.
      stream_description.ports.emplace_back(port_idx);

      // Save the stream and channel indexes for the port.
      rx_port_map.emplace_back(port_to_stream_channel(stream_idx, channel_idx));
    }

    // Setup port.
    for (unsigned channel_idx = 0; channel_idx != stream.channels.size(); ++channel_idx) {
      // Get the port index.
      unsigned port_idx = stream_description.ports[channel_idx];

      // Extract port configuration.
      const radio_configuration::channel& channel = stream.channels[channel_idx];

      // Setup gain.
      if (!set_rx_gain_unprotected(port_idx, channel.gain_dB)) {
        return;
      }

      // Setup frequency.
      if (!set_rx_freq(port_idx, channel.freq)) {
        return;
      }

      // Inform about ignored argument.
      if (!channel.args.empty()) {
        fmt::print("Warning: transmitter {} unused args.\n", port_idx);
      }
    }

    // Add stream description to the list.
    rx_stream_description_list.emplace_back(stream_description);
  }

  // Create baseband gateways.
  for (unsigned i_stream = 0; i_stream != radio_config.tx_streams.size(); ++i_stream) {
    bb_gateways.emplace_back(std::make_unique<radio_yunsdr_baseband_gateway>(
        device, async_executor, notifier, tx_stream_description_list[i_stream], rx_stream_description_list[i_stream]));

    // Early return if the gateway was not successfully created.
    if (!bb_gateways.back()->is_successful()) {
      return;
    }
  }
  // Transition to successfully initialized.
  state = states::SUCCESSFUL_INIT;
}

void radio_session_yunsdr_impl::stop()
{
  // Transition state to stop.
  state = states::STOP;

  // Signal stop for each transmit stream.
  for (auto& gateway : bb_gateways) {
    gateway->get_tx_stream().stop();
  }

  // Signal stop for each receive stream.
  for (auto& gateway : bb_gateways) {
    gateway->get_rx_stream().stop();
  }

  // Wait for streams to join.
  for (auto& gateway : bb_gateways) {
    gateway->get_tx_stream().wait_stop();
    gateway->get_rx_stream().wait_stop();
  }
}

void radio_session_yunsdr_impl::start(baseband_gateway_timestamp init_time)
{
  if (!start_rx_stream(init_time)) {
    fmt::print("Failed to start Rx streams.\n");
  }
}

baseband_gateway_timestamp radio_session_yunsdr_impl::read_current_time()
{
  uint64_t timestamp;
  if (!device.get_time_now(timestamp)) {
    fmt::print("Error retrieving time.\n");
  }
  return static_cast<baseband_gateway_timestamp>(timestamp);
}

bool radio_session_yunsdr_impl::set_tx_freq(unsigned stream_id, double center_freq_Hz)
{
  // Iterate all ports searching for the given stream.
  for (unsigned i_port = 0, end = tx_port_map.size(); i_port != end; ++i_port) {
    // Skip if the stream does not match the given stream.
    if (tx_port_map[i_port].first != stream_id) {
      continue;
    }

    // Set transmit frequency for the port.
    if (!set_tx_freq(i_port, {.center_frequency_Hz = center_freq_Hz, .lo_frequency_Hz = 0.0})) {
      return false;
    }
  }

  return true;
}

bool radio_session_yunsdr_impl::set_rx_freq(unsigned stream_id, double center_freq_Hz)
{
  // Iterate all ports searching for the given stream.
  for (unsigned i_port = 0, end = rx_port_map.size(); i_port != end; ++i_port) {
    // Skip if the stream does not match the given stream.
    if (rx_port_map[i_port].first != stream_id) {
      continue;
    }

    // Set receive frequency for the port.
    if (!set_rx_freq(i_port, {.center_frequency_Hz = center_freq_Hz, .lo_frequency_Hz = 0.0})) {
      return false;
    }
  }

  return true;
}

std::unique_ptr<radio_session> radio_factory_yunsdr_impl::create(const radio_configuration::radio& config,
                                                              task_executor&                    async_task_executor,
                                                              radio_notification_handler&       notifier)
{
  std::unique_ptr<radio_session_yunsdr_impl> session =
      std::make_unique<radio_session_yunsdr_impl>(config, async_task_executor, notifier);
  if (!session->is_successful()) {
    return nullptr;
  }

  return std::move(session);
}

radio_config_yunsdr_config_validator radio_factory_yunsdr_impl::config_validator;
