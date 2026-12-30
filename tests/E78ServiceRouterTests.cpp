#include "E78DigitalService.h"
#include "E78AnalogService.h"
#include "Delphi28046304Device.h"
#include <cassert>
#include <cstdio>

using namespace EmbeddedIOServices;
using namespace E78;

namespace
{
    struct Timer final : ITimerService
    {
        tick_t now = 0;
        tick_t GetTick() override { return now; }
        tick_t GetTicksPerSecond() override { return 1000; }
        void ScheduleCallBack(tick_t) override { assert(false); }
    } timer;

    struct DigitalRecorder final : IDigitalService
    {
        digitalpin_t pin = 0xFFFFU;
        PinDirection direction = In;
        unsigned calls = 0;
        bool value = true;
        DigitalInterrupt callback;
        void InitPin(digitalpin_t p, PinDirection d) override { pin = p; direction = d; ++calls; }
        bool Read(digitalpin_t p) override { pin = p; ++calls; return value; }
        void Write(digitalpin_t p, bool v) override { pin = p; value = v; ++calls; }
        void AttachInterrupt(digitalpin_t p, ITimerService &clock, digital_interrupt_callback_t cb) override
        { pin = p; callback = {clock, std::move(cb)}; ++calls; }
        void DetachInterrupt(digitalpin_t p) override { pin = p; callback = {}; ++calls; }
    };

    struct AnalogRecorder final : IAnalogService
    {
        analogpin_t pin = 0xFFFFU;
        unsigned calls = 0;
        void InitPin(analogpin_t p) override { pin = p; ++calls; }
        float Read(analogpin_t p) override { pin = p; ++calls; return 2.5f; }
    };

    struct SPIRecorder final : ISPIService
    {
        unsigned calls = 0;
        bool Ready() override { ++calls; return true; }
        bool Transfer(const std::uint8_t*, std::uint8_t*, std::size_t,
            spi_transfer_callback_t) override { ++calls; return true; }
    };

    struct DigitalMapping { digitalpin_t connector, hardware; unsigned backend; };
    // Regression snapshots of the connector maps before router conversion.
    constexpr DigitalMapping inputMap[] = {
        {103, 155, 0},
        {104, 115, 0},
        {105, 117, 0},
        {106, 92, 0},
        {107, 175, 0},
        {108, 163, 0},
        {118, 118, 0},
        {133, 203, 0},
        {134, 204, 0},
        {144, 178, 0},
        {147, 190, 0},
        {231, 116, 0},
        {245, 177, 0},
        {256, 146, 0},
        {257, 149, 0},
        {259, 151, 0},
        {260, 148, 0},
        {269, 181, 0},
        {301, 121, 0},
        {302, 123, 0},
        {318, 130, 0},
        {333, 154, 0},
        {334, 157, 0},
        {348, 165, 0},
        {353, 152, 0},
        {354, 153, 0},
        {355, 164, 0},
    };
    constexpr DigitalMapping outputMap[] = {
        {114, 191, 0},
        {127, 29, 1},
        {128, 197, 0},
        {140, 180, 0},
        {141, 185, 0},
        {147, 196, 0},
        {150, 51, 1},
        {151, 10, 2},
        {152, 159, 0},
        {153, 114, 0},
        {154, 9, 2},
        {155, 199, 0},
        {156, 11, 2},
        {201, 52, 1},
        {202, 18, 1},
        {203, 19, 1},
        {204, 20, 1},
        {205, 21, 1},
        {206, 22, 1},
        {207, 23, 1},
        {208, 24, 1},
        {209, 25, 1},
        {210, 8, 1},
        {211, 9, 1},
        {212, 10, 1},
        {214, 2, 1},
        {215, 187, 0},
        {216, 188, 0},
        {217, 53, 1},
        {218, 58, 1},
        {232, 11, 1},
        {233, 54, 1},
        {234, 57, 1},
        {252, 13, 1},
        {253, 55, 1},
        {254, 56, 1},
        {255, 59, 1},
        {272, 12, 1},
        {303, 44, 1},
        {304, 46, 1},
        {305, 45, 1},
        {306, 47, 1},
        {307, 101, 0},
        {308, 6, 1},
        {309, 7, 1},
        {310, 4, 1},
        {311, 0, 1},
        {312, 5, 1},
        {313, 3, 1},
        {314, 43, 1},
        {315, 1, 1},
        {316, 15, 1},
        {317, 41, 1},
        {332, 14, 1},
    };
    struct AnalogMapping { analogpin_t connector, hardware; };
    constexpr AnalogMapping analogMap[] = {
        {263, 0},
        {265, 1},
        {109, 2},
        {359, 3},
        {102, 4},
        {110, 5},
        {344, 7},
        {347, 17},
        {345, 18},
        {112, 19},
        {364, 22},
        {357, 23},
        {246, 24},
        {362, 26},
        {146, 28},
        {346, 30},
        {363, 31},
        {145, 32},
        {111, 33},
        {261, 34},
        {262, 35},
        {356, 36},
        {266, 39},
        {267, 64},
        {367, 68},
        {268, 72},
        {365, 76},
        {358, 80},
        {360, 82},
        {361, 84},
        {264, 86},
        {249, 88},
    };

    void TestDigitalRouting()
    {
        DigitalRecorder mcu, etpu, delphi;
        DigitalRecorder* backends[] = {&mcu, &etpu, &delphi};
        E78DigitalPinMapper mapper{mcu, etpu, delphi};
        E78DigitalService digital(mapper);
        for (const auto& entry : inputMap)
        {
            const auto route = mapper(entry.connector, PinAccess::Input);
            assert(route.service == backends[entry.backend] && route.pin == entry.hardware);
            const auto before = mcu.calls;
            digital.InitPin(entry.connector, In);
            assert(mcu.pin == entry.hardware && mcu.direction == In);
            digital.Read(entry.connector);
            assert(mcu.pin == entry.hardware);
            tick_t received = 0;
            digital.AttachInterrupt(entry.connector, timer, [&](tick_t tick) { received = tick; });
            assert(mcu.pin == entry.hardware && mcu.callback);
            ++timer.now;
            mcu.callback();
            assert(received == timer.now);
            digital.DetachInterrupt(entry.connector);
            assert(mcu.pin == entry.hardware && !mcu.callback);
            assert(mcu.calls == before + 4);
        }
        bool used[64]{};
        for (const auto& entry : outputMap)
        {
            if (entry.backend == 1)
            {
                assert(entry.hardware < 64 && !used[entry.hardware]);
                used[entry.hardware] = true;
            }
            const auto route = mapper(entry.connector, PinAccess::Output);
            auto& backend = *backends[entry.backend];
            assert(route.service == &backend && route.pin == entry.hardware);
            const auto before = backend.calls;
            digital.InitPin(entry.connector, Out);
            assert(backend.pin == entry.hardware && backend.direction == Out);
            digital.Write(entry.connector, true);
            assert(backend.pin == entry.hardware && backend.value);
            assert(backend.calls == before + 2);
            // A connector with an input mapping reads feedback before output state.
            unsigned readBackend = entry.backend;
            auto readPin = entry.hardware;
            for (const auto& input : inputMap)
                if (input.connector == entry.connector)
                { readBackend = input.backend; readPin = input.hardware; break; }
            digital.Read(entry.connector);
            assert(backends[readBackend]->pin == readPin);
        }
        for (digitalpin_t pin : {digitalpin_t(0), digitalpin_t(42), digitalpin_t(999), digitalpin_t(0xFFFF)})
        {
            const auto before = mcu.calls + etpu.calls + delphi.calls;
            digital.InitPin(pin, In);
            digital.InitPin(pin, Out);
            assert(!digital.Read(pin));
            digital.Write(pin, true);
            digital.AttachInterrupt(pin, timer, [](tick_t) {});
            digital.DetachInterrupt(pin);
            assert(mcu.calls + etpu.calls + delphi.calls == before);
        }
        const auto before = mcu.calls + etpu.calls + delphi.calls;
        for (digitalpin_t outputOnly : {digitalpin_t(151), digitalpin_t(154), digitalpin_t(156)})
        {
            digital.InitPin(outputOnly, In);
            digital.AttachInterrupt(outputOnly, timer, [](tick_t) {});
            digital.DetachInterrupt(outputOnly);
        }
        assert(mcu.calls + etpu.calls + delphi.calls == before);
    }

    void TestAnalogRouting()
    {
        AnalogRecorder mcu;
        E78AnalogService analog(E78AnalogPinMapper{mcu});
        for (const auto& entry : analogMap)
        {
            const auto before = mcu.calls;
            analog.InitPin(entry.connector);
            assert(mcu.pin == entry.hardware);
            assert(analog.Read(entry.connector) == 2.5f);
            assert(mcu.pin == entry.hardware && mcu.calls == before + 2);
        }
        const auto before = mcu.calls;
        for (analogpin_t pin : {analogpin_t(0), analogpin_t(42), analogpin_t(999), analogpin_t(0xFFFF)})
        {
            analog.InitPin(pin);
            assert(analog.Read(pin) == 0.0f);
        }
        assert(mcu.calls == before);
    }

    void TestDelphiOutputIntegration()
    {
        DigitalRecorder mcu, etpu;
        SPIRecorder spi;
        Delphi28046304Device device(spi);
        E78DigitalService digital(E78DigitalPinMapper{mcu, etpu, device});
        constexpr digitalpin_t connector[] = {151, 154, 156};
        constexpr std::uint8_t bit[] = {10, 9, 11};
        for (unsigned i = 0; i < 3; ++i)
        {
            digital.InitPin(connector[i], Out);
            assert(!digital.Read(connector[i]));
            digital.Write(connector[i], true);
            assert(device.ReadDiscreteOutput(bit[i]));
            assert(digital.Read(connector[i]));
        }
        // Wider pin numbers must not alias the uint8_t protocol bit index.
        device.Write(265, false);
        device.Write(0xFFFF, false);
        assert(device.Read(9) && !device.Read(265) && !device.Read(0xFFFF));
        digital.Write(154, false);
        assert(!device.ReadDiscreteOutput(9));
        assert(device.ReadDiscreteOutput(10) && device.ReadDiscreteOutput(11));
        digital.AttachInterrupt(154, timer, [](tick_t) { assert(false); });
        digital.DetachInterrupt(154);
        assert(mcu.calls == 0 && etpu.calls == 0);
        // Writes only update the existing cache; the watchdog owns SPI submission.
        assert(spi.calls == 0);
    }
}

int main()
{
    TestDigitalRouting();
    TestAnalogRouting();
    TestDelphiOutputIntegration();
    std::puts("E78 router tests passed: all digital/analog map entries and Delphi output integration.");
}
