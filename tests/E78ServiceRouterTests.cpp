#include "E78DigitalService.h"
#include "E78AnalogService.h"
#include "Delphi28046304Device.h"
#include <cassert>
#include <cstdio>

using namespace EmbeddedIOServices;
using namespace E78;

namespace
{
    struct DigitalRecorder final : IDigitalService
    {
        digitalpin_t pin = 0xFFFFU;
        PinDirection direction = In;
        unsigned calls = 0;
        bool value = true;
        callback_t callback;
        void InitPin(digitalpin_t p, PinDirection d) override { pin = p; direction = d; ++calls; }
        bool Read(digitalpin_t p) override { pin = p; ++calls; return value; }
        void Write(digitalpin_t p, bool v) override { pin = p; value = v; ++calls; }
        void AttachInterrupt(digitalpin_t p, callback_t cb) override
        { pin = p; callback = std::move(cb); ++calls; }
        void DetachInterrupt(digitalpin_t p) override { pin = p; callback = nullptr; ++calls; }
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
        {127, 143, 0},
        {128, 197, 0},
        {140, 180, 0},
        {141, 185, 0},
        {147, 196, 0},
        {150, 166, 0},
        {151, 10, 2},
        {152, 159, 0},
        {153, 114, 0},
        {154, 9, 2},
        {155, 199, 0},
        {156, 11, 2},
        {201, 167, 0},
        {202, 132, 0},
        {203, 133, 0},
        {204, 134, 0},
        {205, 135, 0},
        {206, 136, 0},
        {207, 137, 0},
        {208, 138, 0},
        {209, 139, 0},
        {210, 12, 1},
        {211, 13, 1},
        {212, 14, 1},
        {214, 6, 1},
        {215, 187, 0},
        {216, 188, 0},
        {217, 168, 0},
        {218, 173, 0},
        {232, 15, 1},
        {233, 169, 0},
        {234, 172, 0},
        {252, 1, 1},
        {253, 170, 0},
        {254, 171, 0},
        {255, 174, 0},
        {272, 0, 1},
        {303, 19, 1},
        {304, 17, 1},
        {305, 18, 1},
        {306, 16, 1},
        {307, 101, 0},
        {308, 10, 1},
        {309, 11, 1},
        {310, 8, 1},
        {311, 4, 1},
        {312, 9, 1},
        {313, 7, 1},
        {314, 20, 1},
        {315, 5, 1},
        {316, 3, 1},
        {317, 156, 0},
        {332, 2, 1},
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
        DigitalRecorder mcu, dsi, delphi;
        DigitalRecorder* backends[] = {&mcu, &dsi, &delphi};
        E78DigitalPinMapper mapper{mcu, dsi, delphi};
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
            bool called = false;
            digital.AttachInterrupt(entry.connector, [&] { called = true; });
            assert(mcu.pin == entry.hardware && mcu.callback);
            mcu.callback();
            assert(called);
            digital.DetachInterrupt(entry.connector);
            assert(mcu.pin == entry.hardware && !mcu.callback);
            assert(mcu.calls == before + 4);
        }
        for (const auto& entry : outputMap)
        {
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
            const auto before = mcu.calls + dsi.calls + delphi.calls;
            digital.InitPin(pin, In);
            digital.InitPin(pin, Out);
            assert(!digital.Read(pin));
            digital.Write(pin, true);
            digital.AttachInterrupt(pin, [] {});
            digital.DetachInterrupt(pin);
            assert(mcu.calls + dsi.calls + delphi.calls == before);
        }
        const auto before = mcu.calls + dsi.calls + delphi.calls;
        for (digitalpin_t outputOnly : {digitalpin_t(151), digitalpin_t(154), digitalpin_t(156)})
        {
            digital.InitPin(outputOnly, In);
            digital.AttachInterrupt(outputOnly, [] {});
            digital.DetachInterrupt(outputOnly);
        }
        assert(mcu.calls + dsi.calls + delphi.calls == before);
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
        DigitalRecorder mcu, dsi;
        SPIRecorder spi;
        Delphi28046304Device device(spi);
        E78DigitalService digital(E78DigitalPinMapper{mcu, dsi, device});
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
        digital.AttachInterrupt(154, [] { assert(false); });
        digital.DetachInterrupt(154);
        assert(mcu.calls == 0 && dsi.calls == 0);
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
