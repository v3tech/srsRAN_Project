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

#include "radio_yunsdr_rx_stream.h"

using namespace srsran;

bool radio_yunsdr_rx_stream::receive_block(unsigned&                    nof_rxd_samples,
                                        baseband_gateway_buffer_writer& data,
                                        unsigned                        offset,
                                        uint64_t&                       timestamp)
{
  // Extract number of samples.
  unsigned num_samples = data.get_nof_samples() - offset;

  // Ignore reception if it is not streaming.
  if (state != states::STREAMING) {
    nof_rxd_samples = num_samples;
    return true;
  }

  // Make sure the number of channels is equal.
  srsran_assert(data.get_nof_channels() == nof_channels, "Number of channels does not match.");

  // Flatten buffers.
  static_vector<void*, RADIO_MAX_NOF_CHANNELS> buffs_flat_ptr(nof_channels);
  for (unsigned channel = 0; channel != nof_channels; ++channel) {
    buffs_flat_ptr[channel] = (void*)data[channel].subspan(offset, num_samples).data();
  }

  // Protect concurrent call of reception and stop.
  std::unique_lock<std::mutex> lock(stream_mutex);

  return safe_execution([this, buffs_flat_ptr, num_samples, &timestamp, &nof_rxd_samples]() {
    nof_rxd_samples = yunsdr_read_samples_multiport(stream, (void **)buffs_flat_ptr.data(), num_samples, get_channel_mask(nof_channels), &timestamp);
  });
}

radio_yunsdr_rx_stream::radio_yunsdr_rx_stream(YUNSDR_DESCRIPTOR *yunsdr,
                                         const stream_description&    description,
                                         radio_notification_handler&  notifier_) :
  id(description.id), srate_Hz(description.srate_Hz), notifier(notifier_),
  nof_channels(description.ports.size())
{
  srsran_assert(std::isnormal(srate_Hz) && (srate_Hz > 0.0), "Invalid sampling rate {}.", srate_Hz);

  // Build stream arguments.
  switch (description.otw_format) {
    case radio_configuration::over_the_wire_format::DEFAULT:
    case radio_configuration::over_the_wire_format::SC16:
      //stream_args.otw_format = "sc16";
      break;
    case radio_configuration::over_the_wire_format::SC12:
      //stream_args.otw_format = "sc12";
      break;
    case radio_configuration::over_the_wire_format::SC8:
      //stream_args.otw_format = "sc8";
      break;
  }
  //stream_args.args     = description.args;
  //stream_args.channels = description.ports;

  this->stream = yunsdr;

  state = states::SUCCESSFUL_INIT;
}

bool radio_yunsdr_rx_stream::start()
{
  if (state != states::SUCCESSFUL_INIT) {
    return true;
  }

  std::unique_lock<std::mutex> lock(stream_mutex);

#if 0
  /* The samples of 2ms(sampling rate) is received first,
   * because there will be a delay of 2s when calling the
   * receiving function of yunsdr for the first time */
  int rc = 0;
  void *rx_meta[4] = {nullptr, nullptr, nullptr, nullptr};
  uint64_t timestamp = 0;
  int num_samples = (int)srate_Hz / 1000;
  for (unsigned channel = 0; channel != nof_channels; ++channel) {
    rc = posix_memalign((void **)&rx_meta[channel], 4096, num_samples * sizeof(int));
    assert(rc == 0);
  }

  for (auto i = 0; i < 1000; ++i) {
    safe_execution([this, &rx_meta, num_samples, &timestamp, &rc]() {
      rc = yunsdr_read_samples_multiport(stream, (void **)rx_meta, num_samples, get_channel_mask(nof_channels), &timestamp);
    });
    assert(rc == 0);
  }
  for (unsigned channel = 0; channel != nof_channels; ++channel)
    free(rx_meta[channel]);
#endif

  // Transition to streaming state.
  state = states::STREAMING;

  return true;
}

baseband_gateway_receiver::metadata radio_yunsdr_rx_stream::receive(baseband_gateway_buffer_writer& buffs)
{
  baseband_gateway_receiver::metadata ret = {};
  uint64_t                            timestamp           = 0;
  unsigned                            nsamples            = buffs[0].size();
  unsigned                            rxd_samples_total   = 0;

  // Receive stream in multiple blocks.
  while (rxd_samples_total < nsamples) {
    unsigned rxd_samples = 0;
    if (!receive_block(rxd_samples, buffs, rxd_samples_total, timestamp)) {
        fmt::println("Error: failed receiving packet. {}.\n", get_error_message().c_str());
      return {};
    }

    // Save timespec for first block.
    if (rxd_samples_total == 0) {
      ret.ts = static_cast<baseband_gateway_timestamp>(timestamp);
    }

    // Increase the total amount of received samples.
    rxd_samples_total += rxd_samples;

    // Prepare notification event.
    radio_notification_handler::event_description event = {};
    event.stream_id                                     = id;
    event.channel_id                                    = radio_notification_handler::UNKNOWN_ID;
    event.source                                        = radio_notification_handler::event_source::RECEIVE;
    event.type                                          = radio_notification_handler::event_type::UNDEFINED;

    // Notify if the event type was set.
    if (event.type != radio_notification_handler::event_type::UNDEFINED) {
      notifier.on_radio_rt_event(event);
    }
  }

  // If it reaches here, there is no error.
  return ret;
}

bool radio_yunsdr_rx_stream::stop()
{
  // Transition state to stop before locking to prevent real time priority thread owning the lock constantly.
  state = states::STOP;

  // Protect concurrent call of stop and reception.
  std::unique_lock<std::mutex> lock(stream_mutex);

  return true;
}

void radio_yunsdr_rx_stream::wait_stop()
{
  // nothing to wait here
  return;
}

unsigned radio_yunsdr_rx_stream::get_buffer_size() const
{
  auto max_pkt_size = 1920;
  auto srate = static_cast<unsigned>(srate_Hz);

  switch (srate) {
  case 122880000:
      max_pkt_size = 61440;
      break;
  case 61440000:
      max_pkt_size = 30720;
      break;
  case 30720000:
      max_pkt_size = 15360;
      break;
  case 23040000:
      max_pkt_size = 11520 ;
      break;
  default:
      max_pkt_size = 1920;
      break;
  }

  return max_pkt_size;
}
