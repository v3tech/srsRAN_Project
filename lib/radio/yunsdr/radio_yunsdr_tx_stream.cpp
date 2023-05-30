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

#include "radio_yunsdr_tx_stream.h"
#include "srsran/gateways/baseband/buffer/baseband_gateway_buffer_reader_view.h"
#include "srsran/srsvec/zero.h"
#include <unistd.h>
#include <chrono>
#include <iostream>

using namespace srsran;

//#define USING_LOCAL_CONVERSION
#ifdef USING_LOCAL_CONVERSION
#include <immintrin.h>
#pragma pack(push, 1)
typedef struct yunsdr_meta_v2 {
    uint32_t head;
    uint16_t nsamples;
    uint8_t  port;
    uint8_t  flags;
    uint32_t timestamp_l;
    uint32_t timestamp_h;
    uint32_t padding[12];
    uint32_t payload[0];
}YUNSDR_META_V2;
#pragma pack(pop)

#define SRSRAN_SIMD_F_SIZE    8
#define SRSRAN_SIMD_S_SIZE    16
#define SRSRAN_IS_ALIGNED(PTR) (((size_t)(PTR)&0x1F) == 0)
void srsran_vec_convert_fi_simd(const float *x, int16_t *z, const float scale, const int len) {
  int i = 0;

  __m256  s = _mm256_set1_ps(scale);
  if (SRSRAN_IS_ALIGNED(x) && SRSRAN_IS_ALIGNED(z)) {
    for (; i < len - SRSRAN_SIMD_S_SIZE + 1; i += SRSRAN_SIMD_S_SIZE) {
      __m256  a = _mm256_load_ps(&x[i]);
      __m256  b = _mm256_load_ps(&x[i + SRSRAN_SIMD_F_SIZE]);

      __m256  sa = _mm256_mul_ps(a, s);
      __m256  sb = _mm256_mul_ps(b, s);

      __m256 aa = _mm256_permute2f128_ps(sa, sb, 0x20);
      __m256 bb = _mm256_permute2f128_ps(sa, sb, 0x31);
      __m256i ai = _mm256_cvttps_epi32(aa);
      __m256i bi = _mm256_cvttps_epi32(bb);
      __m256i i16 = _mm256_packs_epi32(ai, bi);

      _mm256_store_si256((__m256i*)&z[i], i16);
    }
  } else {
    for (; i < len - SRSRAN_SIMD_S_SIZE + 1; i += SRSRAN_SIMD_S_SIZE) {
      __m256  a = _mm256_loadu_ps(&x[i]);
      __m256  b = _mm256_loadu_ps(&x[i + SRSRAN_SIMD_F_SIZE]);

      __m256  sa = _mm256_mul_ps(a, s);
      __m256  sb = _mm256_mul_ps(b, s);

      __m256 aa = _mm256_permute2f128_ps(sa, sb, 0x20);
      __m256 bb = _mm256_permute2f128_ps(sa, sb, 0x31);
      __m256i ai = _mm256_cvttps_epi32(aa);
      __m256i bi = _mm256_cvttps_epi32(bb);
      __m256i  i16 = _mm256_packs_epi32(ai, bi);

      _mm256_storeu_si256((__m256i*)&z[i], i16);
    }
  }
}
#endif

void radio_yunsdr_tx_stream::recv_async_msg()
{
  yunsdr_exception_handler exception_handler;
  uint32_t              tx_timeout = 0;
  uint32_t              tx_underflow = 0;
  uint32_t              rx_overflow = 0;

  // Retrieve asynchronous message.
  if (!exception_handler.safe_execution([this, &tx_timeout, &tx_underflow, &rx_overflow]() {
        //std::this_thread::sleep_for(std::chrono::milliseconds(3000));
        //yunsdr_get_channel_event(stream, TX_CHANNEL_TIMEOUT, 1, &tx_timeout);
        //yunsdr_get_channel_event(stream, TX_CHANNEL_UNDERFLOW, 1, &tx_underflow);
        //yunsdr_get_channel_event(stream, RX_CHANNEL_OVERFLOW, 1, &rx_overflow);
      })) {
    fmt::print(stderr,
               "Error: receiving asynchronous message for stream {}. {}.\n",
               stream_id,
               exception_handler.get_error_message().c_str());
    return;
  }

  // Handle event.
  radio_notification_handler::event_description event_description = {};
  event_description.stream_id                                     = stream_id;
  event_description.channel_id                                    = 0;
  event_description.source                                        = radio_notification_handler::event_source::TRANSMIT;
  event_description.type                                          = radio_notification_handler::event_type::UNDEFINED;
  if(tx_timeout) {
    event_description.type = radio_notification_handler::event_type::LATE;
    state_fsm.async_event_late_underflow();
  }
  if(tx_underflow) {
    event_description.type = radio_notification_handler::event_type::UNDERFLOW;
    state_fsm.async_event_late_underflow();
  }
  if(rx_overflow) {
    event_description.type = radio_notification_handler::event_type::OTHER;
  }

  // Notify event if it is defined.
  if (event_description.type != radio_notification_handler::event_type::UNDEFINED) {
    notifier.on_radio_rt_event(event_description);
  }
}

void radio_yunsdr_tx_stream::run_recv_async_msg()
{
  // If stop was called, then stop enqueueing the task.
  if (state_fsm.is_stopping()) {
    state_fsm.async_task_stopped();
    return;
  }

  // Receive asynchronous message.
  recv_async_msg();

  // Enqueue the task again.
  if (not async_executor.defer([this]() { run_recv_async_msg(); })) {
    fmt::print(stderr, "Unable to run recv async YUNSDR stream task");
    state_fsm.async_task_stopped();
  }
}

bool radio_yunsdr_tx_stream::transmit_block(unsigned&                             nof_txd_samples,
                                            const baseband_gateway_buffer_reader& buffs,
                                            unsigned                              buffer_offset,
                                            uint64_t&                             timestamp)
{
  // Extract number of samples.
  unsigned num_samples = buffs[0].size() - buffer_offset;

  // Make sure the number of channels is equal.
  report_fatal_error_if_not(buffs.get_nof_channels() == nof_channels, "Number of channels does not match.");

  // Flatten buffers.
  static_vector<void*, RADIO_MAX_NOF_CHANNELS> buffs_flat_ptr(nof_channels);
  for (unsigned channel = 0; channel != nof_channels; ++channel) {
    buffs_flat_ptr[channel] = (void*)buffs[channel].subspan(buffer_offset, num_samples).data();
  }

  // Notify start of burst.
  if (state_fsm.is_starting()) {
    radio_notification_handler::event_description event_description = {};
    event_description.stream_id                                     = stream_id;
    event_description.channel_id                                    = 0;
    event_description.source = radio_notification_handler::event_source::TRANSMIT;
    event_description.type   = radio_notification_handler::event_type::START_OF_BURST;
    event_description.timestamp.emplace(timestamp);
    notifier.on_radio_rt_event(event_description);
  }

  // Run states.
  if (!state_fsm.transmit_block()) {
    nof_txd_samples = num_samples;
    return true;
  }

  // Notify end of burst.
  if (state_fsm.is_ending()) {
    radio_notification_handler::event_description event_description = {};
    event_description.stream_id                                     = stream_id;
    event_description.channel_id                                    = 0;
    event_description.source = radio_notification_handler::event_source::TRANSMIT;
    event_description.type   = radio_notification_handler::event_type::END_OF_BURST;
    event_description.timestamp.emplace(timestamp);
    notifier.on_radio_rt_event(event_description);
  }

  //auto start = std::chrono::steady_clock::now();
#ifndef USING_LOCAL_CONVERSION
  // Safe transmission.
  return safe_execution([this, buffs_flat_ptr, num_samples, &timestamp, &nof_txd_samples]() {
    nof_txd_samples = yunsdr_write_samples_multiport(stream, (const void **)buffs_flat_ptr.data(), num_samples, get_channel_mask(nof_channels), timestamp, tx_end?1:0);
  });
#else
  for (unsigned channel = 0; channel != nof_channels; ++channel) {
    float *src = (float *)(buffs_flat_ptr[channel]);
    YUNSDR_META_V2 *ptr = (YUNSDR_META_V2 *)((uint32_t *)tx_meta + (num_samples + sizeof(YUNSDR_META_V2) / 4) * channel);
    ptr->head = 0xdeadbeef;
    ptr->nsamples = num_samples;
    ptr->port = channel;
    ptr->flags = (tx_end?1:0);
    ptr->timestamp_l = (uint32_t)timestamp;
    ptr->timestamp_h = (uint32_t)(timestamp >> 32);
    srsran_vec_convert_fi_simd(src, (int16_t *)ptr->payload, 32767, num_samples * 2);
  }
  return safe_execution([this, num_samples, &timestamp, &nof_txd_samples]() {
    nof_txd_samples = yunsdr_write_samples_zerocopy(stream, (void *)tx_meta, (num_samples + sizeof(YUNSDR_META_V2) / 4) * nof_channels, (RF_TX_CHANNEL)nof_channels, timestamp);
  });
#endif
  //auto end = std::chrono::steady_clock::now();

  //std::cout << "Elapsed time in nanoseconds: "
  //    << std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count()
  //    << " ns " << "for " << num_samples << " samples[" << nof_channels << " channels]" << std::endl;
  //return nof_txd_samples;
}

radio_yunsdr_tx_stream::radio_yunsdr_tx_stream(YUNSDR_DESCRIPTOR      *yunsdr,
                                         const stream_description&    description,
                                         task_executor&               async_executor_,
                                         radio_notification_handler&  notifier_) :
  stream_id(description.id),
  async_executor(async_executor_),
  notifier(notifier_),
  srate_hz(description.srate_hz),
  nof_channels(description.ports.size())
{
  srsran_assert(std::isnormal(srate_hz) && (srate_hz > 0.0), "Invalid sampling rate {}.", srate_hz);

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

  // Notify FSM that it was successfully initialized.
  state_fsm.init_successful();

  // Create asynchronous task.
  run_recv_async_msg();

  int rc = posix_memalign((void**)&tx_meta, 4096, 1228800 * sizeof(int) * (nof_channels + 1));
  if (rc) {
      std::cout << "Failed to alloc memory" << std::endl;
  }
}

void radio_yunsdr_tx_stream::transmit(const baseband_gateway_buffer_reader&         data,
                                      const baseband_gateway_transmitter_metadata& tx_md)
{
  // Protect stream transmitter.
  std::unique_lock<std::mutex> lock(stream_transmit_mutex);

  uint64_t timestamp = static_cast<uint64_t>(tx_md.ts);

  bool tx_start_padding = tx_md.tx_start.has_value();
  bool tx_end_padding   = tx_md.tx_end.has_value();

  unsigned nsamples          = data.get_nof_samples();
  unsigned txd_samples_total = 0;

  if (tx_start_padding) {
    // Set the timespec to the start of the actual transmission if there is head padding in the buffer.
    timestamp = tx_md.ts + static_cast<baseband_gateway_timestamp>(tx_md.tx_start.value());
  }
  // Determine actual transmission range.
  unsigned data_start = tx_start_padding ? tx_md.tx_start.value() : 0;
  unsigned data_nof_samples = tx_end_padding ? tx_md.tx_end.value() - data_start : data.get_nof_samples() - data_start;

  // Don't pass the transmission data to libyunsdr if the transmit buffer is empty.
  baseband_gateway_buffer_reader_view tx_data =
      tx_md.is_empty ? baseband_gateway_buffer_reader_view(data, 0, 0)
                                         : baseband_gateway_buffer_reader_view(data, data_start, data_nof_samples);
  nsamples = tx_data.get_nof_samples();

  if (!tx_md.is_empty && tx_md.tx_end.has_value())
      tx_end = true;
  else if(tx_end && tx_md.is_empty)
      tx_end = true;
  else
      tx_end = false;

  // Receive stream in multiple blocks.
  while (txd_samples_total < nsamples) {
    unsigned txd_samples = 0;
    if (!transmit_block(txd_samples, tx_data, txd_samples_total, timestamp)) {
        fmt::println("Error: failed transmitting packet. {}.\n", get_error_message().c_str());
      return;
    }

    // Save timespec for first block.
    timestamp += txd_samples;

    // Increment the total amount of received samples.
    txd_samples_total += txd_samples;
  }
}

void radio_yunsdr_tx_stream::stop()
{
  state_fsm.stop();
  std::unique_lock<std::mutex> transmit_lock(stream_transmit_mutex);

  // Notify end of burst.
  radio_notification_handler::event_description event_description = {};
  event_description.stream_id                                     = stream_id;
  event_description.channel_id                                    = 0;
  event_description.source = radio_notification_handler::event_source::TRANSMIT;
  event_description.type   = radio_notification_handler::event_type::END_OF_BURST;
  notifier.on_radio_rt_event(event_description);
}

void radio_yunsdr_tx_stream::wait_stop()
{
  state_fsm.wait_stop();
}

unsigned radio_yunsdr_tx_stream::get_buffer_size() const
{
  auto max_pkt_size = 1920;
  auto srate = static_cast<unsigned>(srate_hz);

  switch (srate) {
  case 122880000:
  case 61440000:
      max_pkt_size = 30720;
      break;
  case 30720000:
      max_pkt_size = 15360;
      break;
  case 23040000:
      max_pkt_size = 11520;
      break;
  default:
      max_pkt_size = 1920;
      break;
  }

  return max_pkt_size;
}
