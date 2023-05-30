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

#include <condition_variable>
#include <mutex>

#pragma GCC diagnostic push
#ifdef __clang__
#pragma GCC diagnostic ignored "-Wall"
#else // __clang__
#pragma GCC diagnostic ignored "-Wsuggest-override"
#endif // __clang__
#pragma GCC diagnostic pop

namespace srsran {

class radio_yunsdr_tx_stream_fsm
{
private:

  /// Defines the Tx stream internal states.
  enum class states {
    /// Indicates the stream was not initialized successfully.
    UNINITIALIZED = 0,
    /// Indicates the stream is ready to start burst.
    START_BURST,
    /// Indicates the stream is transmitting a burst.
    IN_BURST,
    /// Indicates an end-of-burst must be transmitted and abort any transmission.
    END_OF_BURST,
    /// Signals a stop to the asynchronous thread.
    WAIT_STOP,
    /// Indicates the asynchronous thread is notify_stop.
    STOPPED
  };

  /// Indicates the current state.
  states state;

  /// Protects the class concurrent access.
  mutable std::mutex mutex;
  /// Condition variable to wait for certain states.
  std::condition_variable cvar;

public:
  /// \brief Notifies that the transmit stream has been initialized successfully.
  void init_successful()
  {
    std::unique_lock<std::mutex> lock(mutex);
    state = states::START_BURST;
  }

  /// \brief Notifies a late or an underflow event.
  /// \remark Transitions state end of burst if it is in a burst.
  /// \param[in] time_spec Indicates the time the underflow event occurred.
  void async_event_late_underflow()
  {
    std::unique_lock<std::mutex> lock(mutex);
    if (state == states::IN_BURST) {
      state            = states::END_OF_BURST;
    }
  }

  /// \brief Notifies a new block transmission.
  /// \param[out] metadata Provides the destination of the required metadata.
  /// \param[in] time_spec Indicates the transmission time.
  /// \return True if the block shall be transmitted. False if the block shall be ignored.
  bool transmit_block()
  {
    std::unique_lock<std::mutex> lock(mutex);
    switch (state) {
      case states::START_BURST:
        // Transition to in-burst.
        state = states::IN_BURST;
        break;
      case states::IN_BURST:
        // All good.
        break;
      case states::END_OF_BURST:
        state = states::IN_BURST;
        break;
      case states::UNINITIALIZED:
      case states::WAIT_STOP:
      case states::STOPPED:
        // Ignore transmission.
        return false;
    }

    // Transmission shall not be ignored.
    return true;
  }

  void stop()
  {
    std::unique_lock<std::mutex> lock(mutex);
    state = states::WAIT_STOP;
  }

  bool is_stopping() const
  {
    std::unique_lock<std::mutex> lock(mutex);
    return state == states::WAIT_STOP;
  }

  bool is_starting() const
  {
    std::unique_lock<std::mutex> lock(mutex);
    return state == states::START_BURST;
  }

  bool is_ending() const
  {
    std::unique_lock<std::mutex> lock(mutex);
    return state == states::END_OF_BURST;
  }

  void wait_stop()
  {
    std::unique_lock<std::mutex> lock(mutex);
    while (state != states::STOPPED) {
      cvar.wait(lock);
    }
  }

  /// Notifies the asynchronous task has notify_stop.
  void async_task_stopped()
  {
    std::unique_lock<std::mutex> lock(mutex);
    state = states::STOPPED;
    cvar.notify_all();
  }
};

} // namespace srsran
