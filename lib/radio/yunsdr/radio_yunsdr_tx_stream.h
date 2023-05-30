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

#include "radio_yunsdr_exception_handler.h"
#include "radio_yunsdr_tx_stream_fsm.h"
#include "srsran/gateways/baseband/baseband_gateway_transmitter.h"
#include "srsran/gateways/baseband/buffer/baseband_gateway_buffer_dynamic.h"
#include "srsran/gateways/baseband/buffer/baseband_gateway_buffer_reader.h"
#include "srsran/radio/radio_configuration.h"
#include "srsran/radio/radio_notification_handler.h"
#include "srsran/support/executors/task_executor.h"
#include <mutex>

#include <yunsdr_api_ss.h>

namespace srsran {

/// Implements a gateway transmitter based on YUNSDR transmit stream.
class radio_yunsdr_tx_stream : public baseband_gateway_transmitter, public yunsdr_exception_handler
{
private:
  void *tx_meta;
  /// Indicates the stream identification for notifications.
  unsigned stream_id;
  /// Task executor for asynchronous messages.
  task_executor& async_executor;
  /// Radio notification interface.
  radio_notification_handler& notifier;
  /// Owns the Tx stream.
  YUNSDR_DESCRIPTOR *stream;
  /// Protects concurrent stream transmit.
  std::mutex stream_transmit_mutex;
  /// Sampling rate in Hz.
  double srate_hz;
  /// Indicates the number of channels.
  unsigned nof_channels;
  bool tx_end;
  /// Indicates the current internal state.
  radio_yunsdr_tx_stream_fsm state_fsm;

  /// Receive asynchronous message.
  void recv_async_msg();

  /// Runs the asynchronous message reception through the asynchronous task executor.
  void run_recv_async_msg();

  inline unsigned get_channel_mask(unsigned _nof_channels)
  {
    auto chan_mask = 0x1;
    switch (nof_channels) {
    case 4:
        chan_mask = 0xf;break;
    case 3:
        chan_mask = 0x7;break;
    case 2:
        chan_mask = 0x3;break;
    case 1:
    default:
        chan_mask = 0x1;break;
    }

    return chan_mask;
  }

  /// \brief Transmits a single baseband block.
  /// \param[out] nof_txd_samples Number of transmitted samples.
  /// \param[in] data             Buffer to transmit.
  /// \param[in] offset           Sample offset in the transmit buffers.
  /// \param[in] time_spec        Transmission timestamp.
  /// \return True if no exception is caught in the transmission process, false otherwise.
  bool transmit_block(unsigned&                             nof_txd_samples,
                      const baseband_gateway_buffer_reader& data,
                      unsigned                              offset,
                      uint64_t&                             timestamp);

public:
  /// Describes the necessary parameters to create an YUNSDR transmit stream.
  struct stream_description {
    /// Identifies the stream.
    unsigned id;
    /// Over-the-wire format.
    radio_configuration::over_the_wire_format otw_format;
    /// Sampling rate in Hz.
    double srate_hz;
    /// Stream arguments.
    std::string args;
    /// Indicates the port indexes for the stream.
    std::vector<size_t> ports;
  };

  /// \brief Constructs an YUNSDR transmit stream.
  /// \param[in] yunsdr Provides the YUNSDR context.
  /// \param[in] description Provides the stream configuration parameters.
  /// \param[in] async_executor_ Provides the asynchronous task executor.
  /// \param[in] notifier_ Provides the radio event notification handler.
  radio_yunsdr_tx_stream(YUNSDR_DESCRIPTOR         *yunsdr,
                      const stream_description&    description,
                      task_executor&               async_executor_,
                      radio_notification_handler&  notifier_);

  /// Gets the optimal transmitter buffer size.
  unsigned get_buffer_size() const;

  // See interface for documentation.
  void transmit(const baseband_gateway_buffer_reader&        data,
                const baseband_gateway_transmitter_metadata& metadata) override;

  /// Stop the transmission.
  void stop();

  /// Wait until radio is notify_stop.
  void wait_stop();
};
} // namespace srsran
