#include "tuner_helper.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
std::array<std::array<uint8_t, 256>, 16> registers;
std::vector<uint8_t> pending_request;
uint8_t current_page = 0;
size_t writes = 0;
size_t transfers = 0;
int transfer_error = LIBUSB_SUCCESS;
std::chrono::milliseconds transfer_delay{0};
unsigned last_timeout = 0;
std::vector<unsigned> transfer_timeouts;
bool short_write = false;
bool short_register_read = false;
bool short_counters = false;
bool invalid_counters = false;
unsigned counter_reads = 0;
unsigned audio_reads = 0;

void require(const bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void test_background_subchannel() {
    std::vector<uint8_t> audio;
    std::vector<uint8_t> background;
    TunerHelper helper(0, nullptr, nullptr, [&](const std::vector<uint8_t> &data) {
        audio = data;
    },
        [&](const std::vector<uint8_t> &data) {
            background = data;
        });

    helper.open_subchannel(10);
    registers[TunerHelper::REGISTER_PAGE_DD][0x31] = 0xA7;
    helper.open_background_subchannel(30);
    const auto &dd = registers[TunerHelper::REGISTER_PAGE_DD];
    require(dd[0x3A] == (0x80 | 10), "Background selection replaced the audio subchannel");
    require(dd[0x3D] == (0x80 | 30) && dd[0x47] == 0x05, "Background subchannel memory was not enabled");
    require(dd[0x31] == 0xA4 && dd[0x50] == 2 && dd[0x51] == 0, "Background header or threshold configuration is incorrect");

    const auto previous_writes = writes;
    helper.open_background_subchannel(30);
    require(writes == previous_writes, "Selecting an unchanged background subchannel reset its memory");

    registers[TunerHelper::REGISTER_PAGE_DD][TunerHelper::INT_E_STATL] = TunerHelper::MSC1_E_INT | TunerHelper::MSC0_E_INT;
    require(helper.read_data(), "A primary FIFO block did not request another receive cycle");
    require(audio == std::vector<uint8_t>(2048, 0xA1), "Audio data was not delivered through the primary callback");
    require(background == std::vector<uint8_t>(512, 0xB0), "SPI data was not delivered through the background callback");
    require(dd[TunerHelper::INT_E_STATL] == 0, "Both memory interrupts must be acknowledged");

    audio.clear();
    background.clear();
    registers[TunerHelper::REGISTER_PAGE_DD][TunerHelper::INT_E_STATL] = TunerHelper::MSC1_E_INT | TunerHelper::MSC0_E_OVER_FLOW;
    helper.read_data();
    require(!audio.empty() && background.empty(), "Background overrun interrupted the primary audio path");
    require(dd[0x47] == 0x05 && dd[0x3A] == (0x80 | 10), "Background overrun recovery changed the audio configuration");

    audio.clear();
    registers[TunerHelper::REGISTER_PAGE_DD][TunerHelper::INT_E_STATL] = TunerHelper::MSC1_E_OVER_FLOW | TunerHelper::MSC0_E_INT;
    require(!helper.read_data(), "A primary overrun must not request a busy receive cycle");
    require(audio.empty() && !background.empty(), "Primary overrun prevented background data from being read");

    registers[TunerHelper::REGISTER_PAGE_DD][TunerHelper::INT_E_STATL] = 0;
    require(!helper.read_data(), "An idle receiver must retain its poll delay");

    helper.close_background_subchannel();
    require(dd[0x3D] == 0 && dd[0x47] == 0 && dd[0x3A] == (0x80 | 10), "Closing the background subchannel changed audio reception");
    require(helper.take_usb_error() == LIBUSB_SUCCESS, "Mocked transfers unexpectedly reported a USB error");
}

void test_signal_counter_burst() {
    const TunerHelper helper(0, nullptr, nullptr, nullptr);
    auto &dd = registers[TunerHelper::REGISTER_PAGE_DD];
    dd[0x37] = 1;
    dd[0xFB] = 3;
    dd[0xD7] = 0x10;
    // period=1,000,000, errors=1234 -> CER=12 per 10,000.
    const std::array<uint8_t, 8> counters{0, 0x0F, 0x42, 0x40, 0, 0, 0x04, 0xD2};
    std::copy(counters.begin(), counters.end(), dd.begin() + 0x88);
    const auto before = transfers;
    auto status = helper.get_signal_status();
    require(status.ofdm_lock && status.fec_lock && status.fec_sync && status.msc_cer_valid && status.msc_cer == 12, "Burst counter values changed reception quality");
    require(transfers - before == 9 && counter_reads == 1, "Signal polling did not use one counter burst");
    short_counters = true;
    status = helper.get_signal_status();
    require(!status.msc_cer_valid && helper.take_usb_error() == LIBUSB_ERROR_IO, "Short counter read was accepted as good reception");
    short_counters = false;
    invalid_counters = true;
    status = helper.get_signal_status();
    require(!status.msc_cer_valid && helper.take_usb_error() == LIBUSB_ERROR_IO, "Malformed counter response was accepted");
    invalid_counters = false;
    dd[0x37] = 0;
    const auto previous_counters = counter_reads;
    require(!helper.get_signal_status().ofdm_lock && counter_reads == previous_counters, "Unlocked receiver still read CER counters");
}

void test_audio_drain_before_callbacks() {
    std::vector<char> order;
    bool retune = false;
    const auto reads_before = audio_reads;
    TunerHelper *active_helper = nullptr;
    TunerHelper helper(
        0,
        nullptr,
        [&](const std::vector<uint8_t> &) {
            require(audio_reads > reads_before, "FIC processing delayed the pending audio FIFO read");
            require((registers[TunerHelper::REGISTER_PAGE_DD][TunerHelper::INT_E_STATL] & TunerHelper::MSC1_INTR_BITS) == 0, "Audio FIFO interrupt was not acknowledged before callbacks");
            order.push_back('f');
            if (retune) {
                active_helper->open_subchannel(11);
            }
        },
        [&](const std::vector<uint8_t> &data) {
            require(data == std::vector<uint8_t>(2048, 0xA1), "Draining first changed the audio payload");
            order.push_back('a');
        },
        [&](const std::vector<uint8_t> &) {
            order.push_back('b');
        }
    );
    active_helper = &helper;
    helper.open_subchannel(10);
    helper.open_background_subchannel(30);
    auto &status =
        registers[TunerHelper::REGISTER_PAGE_DD][TunerHelper::INT_E_STATL];
    status = TunerHelper::FIC_E_INT | TunerHelper::MSC1_E_INT |
        TunerHelper::MSC0_E_INT;
    helper.read_data();
    require(order == std::vector<char>{'f', 'a', 'b'}, "Draining first changed decoder callback ordering");

    order.clear();
    retune = true;
    status = TunerHelper::FIC_E_INT | TunerHelper::MSC1_E_INT;
    helper.read_data();
    require(
        order == std::vector<char>{'f'},
        "An old audio block survived a subchannel change in the FIC callback"
    );
}

void test_register_page_reuse() {
    const TunerHelper helper(0, nullptr, nullptr, nullptr);
    registers[TunerHelper::REGISTER_PAGE_DD][TunerHelper::INT_E_STATL] = 0;
    const auto before = transfers;
    require(!helper.read_data() && !helper.read_data(), "Idle reads unexpectedly delivered audio");
    require(transfers - before == 5, "Idle polls repeated the same confirmed register page selection");

    const auto before_same = transfers;
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before_same, "Read-only access discarded the confirmed page");
    helper.switch_page(TunerHelper::REGISTER_PAGE_RF);
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before_same + 2 && current_page == TunerHelper::REGISTER_PAGE_DD, "Switching pages reused a stale selection");

    const auto before_write = transfers;
    helper.set_register(0x20, 0x55);
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before_write + 2, "A register write retained an uncertain page");
    helper.set_register(0x03, TunerHelper::REGISTER_PAGE_RF);
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(current_page == TunerHelper::REGISTER_PAGE_DD, "A direct page-register write left the wrong page selected");

    const auto before_ack = transfers;
    helper.set_register(TunerHelper::INT_E_UCLRL, 0x04);
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before_ack + 2, "An interrupt write incorrectly bypassed page invalidation");

    const TunerHelper fresh(0, nullptr, nullptr, nullptr);
    const auto before_fresh = transfers;
    fresh.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before_fresh + 1, "A new helper trusted another device's register page");
}

void test_register_page_error_recovery() {
    TunerHelper helper(0, nullptr, nullptr, nullptr);
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    transfer_error = LIBUSB_ERROR_IO;
    helper.read_register(0x37);
    transfer_error = LIBUSB_SUCCESS;
    auto before = transfers;
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before + 1 && helper.take_usb_error() == LIBUSB_ERROR_IO, "A failed read retained a confirmed page");

    short_write = true;
    helper.switch_page(TunerHelper::REGISTER_PAGE_RF);
    short_write = false;
    before = transfers;
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before + 1 && helper.take_usb_error() == LIBUSB_ERROR_IO, "A short page write retained an old or unconfirmed page");

    short_register_read = true;
    helper.read_register(0x37);
    short_register_read = false;
    before = transfers;
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before + 1 && helper.take_usb_error() == LIBUSB_ERROR_IO, "A short register reply retained a confirmed page");

    before = transfers;
    {
        const auto operation = helper.begin_operation(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
        require(!operation.succeeded() && transfers == before, "Page reuse ignored the hardware deadline");
    }
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before + 1 && helper.take_usb_error() == LIBUSB_ERROR_TIMEOUT, "A timed out operation retained its page in a new operation");

    helper.cancel_operations();
    before = transfers;
    helper.switch_page(TunerHelper::REGISTER_PAGE_DD);
    require(transfers == before && helper.get_usb_status().errors == 4, "Page reuse ignored cancellation or counted it as a new USB failure");
}

void test_hardware_deadline() {
    const TunerHelper helper(0, nullptr, nullptr, nullptr);
    transfer_delay = std::chrono::milliseconds(8);
    const auto before = transfers;
    const auto start = std::chrono::steady_clock::now();

    {
        const auto operation = helper.begin_operation(std::chrono::milliseconds(30));
        require(!helper.power_up(), "Initialization ignored the enclosing hardware deadline");
        require(!operation.succeeded(), "A timed out operation reported success");
        const auto failed_transfers = transfers;
        helper.set_register(1, 2);
        require(transfers == failed_transfers, "USB access continued after the operation failed");
    }

    require(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(200), "USB timeouts accumulated beyond the operation budget");
    require(transfers - before <= 4 && last_timeout < 30, "Remaining operation time did not limit USB transfers");
    // Compare requested budgets rather than assuming sub-tick sleep precision.
    const auto first_timeout = transfer_timeouts.end() - static_cast<std::ptrdiff_t>(transfers - before);
    require(std::adjacent_find(first_timeout, transfer_timeouts.end(), [](const auto previous, const auto next) {
        return next >= previous;
    }) == transfer_timeouts.end(),
        "USB timeout budgets did not shrink with elapsed operation time");
    require(helper.take_usb_error() == LIBUSB_ERROR_TIMEOUT, "The deadline did not report a timeout");
    const auto status = helper.get_usb_status();
    require(status.errors == 1 && status.timeouts == 1 && status.last_error_time > 0, "Timeout diagnostics were lost or counted repeatedly");
    transfer_delay = std::chrono::milliseconds(0);
    registers[TunerHelper::REGISTER_PAGE_RF][0x15] = 3;
    require(helper.power_up(), "A fresh operation did not recover after a timeout");
    require(helper.get_usb_status().last_error == LIBUSB_ERROR_TIMEOUT, "A successful operation erased the last USB error");
}

void test_device_loss_and_cancellation() {
    TunerHelper helper(0, nullptr, nullptr, nullptr);
    transfer_error = LIBUSB_ERROR_NO_DEVICE;
    const auto before = transfers;
    require(!helper.power_up(), "Initialization succeeded after device loss");
    require(transfers == before + 1, "Initialization continued USB transfers after device loss");
    transfer_error = LIBUSB_SUCCESS;
    require(!helper.set_frequency(178352), "A disconnected device accepted another operation");
    require(transfers == before + 1, "A disconnected device was accessed again");
    require(helper.take_usb_error() == LIBUSB_ERROR_NO_DEVICE, "Device loss was not preserved for the receiver");

    TunerHelper cancelled(0, nullptr, nullptr, nullptr);
    cancelled.cancel_operations();
    require(!cancelled.power_up(), "Cancelled initialization reported success");
    require(transfers == before + 1, "Cancelled operations still issued USB transfers");
    require(cancelled.get_usb_status().errors == 0, "Stopping the tuner was counted as a USB failure");
}

void test_short_usb_write() {
    const TunerHelper helper(0, nullptr, nullptr, nullptr);
    short_write = true;
    const auto before = transfers;
    require(!helper.power_up(), "An incomplete USB request was accepted");
    require(transfers == before + 1 && helper.take_usb_error() == LIBUSB_ERROR_IO, "An incomplete request did not abort the operation");
    short_write = false;
}

}

extern "C" int libusb_bulk_transfer(libusb_device_handle *, const unsigned char endpoint, unsigned char *data, const int length, int *transferred, const unsigned timeout) {
    transfers++;
    last_timeout = timeout;
    transfer_timeouts.push_back(timeout);
    *transferred = 0;
    require(timeout > 0, "A zero USB timeout would allow an unbounded transfer");

    if (transfer_delay.count() > 0) {
        std::this_thread::sleep_for(std::min(transfer_delay, std::chrono::milliseconds(timeout)));

        if (transfer_delay.count() >= timeout) {
            return LIBUSB_ERROR_TIMEOUT;
        }
    }

    if (transfer_error != LIBUSB_SUCCESS) {
        return transfer_error;
    }

    if (short_write && endpoint == TunerHelper::ENDPOINT_OUT) {
        *transferred = length - 1;
        return LIBUSB_SUCCESS;
    }

    if (endpoint == TunerHelper::ENDPOINT_OUT) {
        pending_request.assign(data, data + length);

        if (length == 6 && data[0] == 0x21) {
            writes++;

            if (data[4] == 0x03) {
                current_page = data[5];
            } else {
                registers[current_page][data[4]] = data[5];

                if (current_page == TunerHelper::REGISTER_PAGE_DD && data[4] == TunerHelper::INT_E_UCLRL) {
                    auto &status = registers[current_page][TunerHelper::INT_E_STATL];

                    if (data[5] & 0x04) {
                        status &= static_cast<uint8_t>(~TunerHelper::MSC1_INTR_BITS);
                    }

                    if (data[5] & 0x02) {
                        status &= static_cast<uint8_t>(~TunerHelper::MSC0_INTR_BITS);
                    }
                }
            }
        }

        *transferred = length;
        return LIBUSB_SUCCESS;
    }

    if (pending_request.size() == 4 && length == 4) {
        std::fill(data, data + length, 0);
        *transferred = length;
        return LIBUSB_SUCCESS;
    }

    if (pending_request.size() != 5 || length < 5) {
        return LIBUSB_ERROR_IO;
    }

    std::fill(data, data + length, 0);

    if (pending_request[2] == 1 && pending_request[3] == 0) {
        data[4] = registers[current_page][pending_request[4]];
        *transferred = short_register_read ? 4 : 5;
        return LIBUSB_SUCCESS;
    }

    const size_t count = static_cast<size_t>(pending_request[2]) | static_cast<size_t>(pending_request[3]) << 8;

    if (count + 4 > static_cast<size_t>(length)) {
        return LIBUSB_ERROR_OVERFLOW;
    }

    if (current_page == TunerHelper::REGISTER_PAGE_DD && pending_request[4] == 0x88 && count == 8) {
        counter_reads++;
        data[0] = invalid_counters ? 0xFF : 0xA2;
        data[2] = 8;
        std::copy_n(registers[current_page].begin() + 0x88, 8, data + 4);
        *transferred = short_counters ? 11 : 12;
        return LIBUSB_SUCCESS;
    }

    std::fill(data + 4, data + 4 + count, current_page == TunerHelper::REGISTER_PAGE_MSC1 ? 0xA1 : 0xB0);
    if (current_page == TunerHelper::REGISTER_PAGE_MSC1) {
        audio_reads++;
    }
    *transferred = static_cast<int>(count + 4);
    return LIBUSB_SUCCESS;
}

int main() {
    try {
        test_background_subchannel();
        test_hardware_deadline();
        test_device_loss_and_cancellation();
        test_short_usb_write();
        test_signal_counter_burst();
        test_audio_drain_before_callbacks();
        test_register_page_reuse();
        test_register_page_error_recovery();
        std::cout << "Background reception, page reuse/recovery, hardware deadlines, device loss and cancellation tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
