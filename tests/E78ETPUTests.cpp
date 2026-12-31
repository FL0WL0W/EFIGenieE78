#include "Operations/EFIGenieOperationRegistry.h"
#include "EmbeddedIOOperationServices.h"
#include "E78DigitalService.h"
#include "MPC5xxxETPUDigitalService.h"
#include "MPC5xxxETPUPwmService.h"
#include "InstructionImage.h"
#include <cassert>

using namespace EmbeddedIOServices;
using namespace OperationArchitecture;
using namespace EFIGenie;
using namespace EmbeddedIOOperations;
using namespace MPC5xxx;

namespace
{
    struct Timer : ITimerService
    {
        tick_t GetTick() override { return 0; }
        tick_t GetTicksPerSecond() override { return 1000000; }
        void ScheduleCallBack(tick_t) override { assert(false); }
    } timer;

    struct Driver : IETPUService
    {
        uint16_t owner = 0xffff;
        uint16_t last = 0xffff;
        bool level = false;
        float period = 0;
        float width = 0;
        Capture capture{};
        Pulse pulse{};
        unsigned schedules = 0;
        unsigned cancellations = 0;
        bool Synchronize(ITimerService &) override { return true; }
        bool Write(uint16_t channel, bool high) override
        {
            last = channel;
            level = high;
            return true;
        }
        bool Read(uint16_t) const override { return level; }
        bool WritePWM(uint16_t channel, float p, float w) override
        {
            last = channel;
            period = p;
            width = w;
            return true;
        }
        void ReadPWM(uint16_t channel, float &p, float &w) const override
        {
            assert(channel == last);
            p = period;
            w = width;
        }
        bool Acquire(uint16_t channel, bool inverted) override
        {
            assert(last == channel && level == inverted);
            if (owner != 0xffff) return false;
            owner = channel;
            capture = {};
            return true;
        }
        void Release(uint16_t channel) override { assert(owner == channel); owner = 0xffff; }
        Capture Captures(uint16_t channel) const override { assert(owner == channel); return capture; }
        bool Schedule(uint16_t channel, uint32_t sequence, const Pulse &p) override
        {
            assert(owner == channel && sequence == capture.Sequence);
            pulse = p;
            ++schedules;
            return true;
        }
        void Cancel(uint16_t channel) override { assert(owner == channel); ++cancellations; }
    } driver;

    MPC5xxxETPUDigitalService output(driver);
    E78::E78DigitalService digital({output, output, output});
    constexpr IDigitalService *digitalService = &digital;
    constexpr ITimerService *timerService = &timer;
    Interpreter interpreter;
    struct Services : EmbeddedIOOperationServices<&interpreter, timerService, digitalService>
    {
        static constexpr IETPUService *ETPUService = &driver;
        static uint16_t ETPUChannel(uint16_t pin) { return E78::ETPUChannel(pin); }
    };
    VariableMap variables;
    // A valid operation with the same payload and signature must not
    // accidentally be treated as the hardware DigitalPinWrite binding.
    constexpr auto entries = CombineOperations(EFIGenieOperationRegistry<Services>::Entries<&variables>,
        MakeOperations(Bind<Operation_DigitalPinWrite, digitalService>(50000)));
    InstructionImage image;
    Operation<&interpreter> scheduler;

    bool Load(bool ignition, uint16_t pin, uint8_t flags = 0, uint32_t child = 20007, bool duplicate = false)
    {
        interpreter.Clear();
        image = {};
        Root roots[2]{};
        for (int i = 0; i < (duplicate ? 2 : 1); ++i)
        {
            auto parent = image.open(ignition ? 40006 : 40007);
            if (ignition) image.append(Operation_EngineScheduleIgnitionConfig<&interpreter>{180});
            else image.append(Operation_EngineScheduleInjectionConfig<&interpreter>{180, Middle});
            image.leaf(child, Operation_DigitalPinWriteConfig{pin, flags, 0});
            image.close(parent);
            roots[i].Signature = {2, uint8_t(ignition ? 5 : 4)};
        }
        if (!interpreter.Load(image.words.data(), image.bytes(), image.operations(),
            entries.data(), entries.size(), roots, duplicate ? 2 : 1)) return false;
        scheduler.Address = roots[0].Address;
        return true;
    }
}

int main()
{
    MPC5xxxETPUPwmService pwm(driver);
    E78::E78PwmService routed({pwm});
    routed.InitOutput(210, .01f, .005f);
    assert(driver.last == 8 && routed.ReadDuty(210) == .5f);
    routed.WriteDuty(210, .25f);
    assert(driver.width == .0025f);
    routed.WritePeriodAndPulseWidth(201, .01f, .02f);
    assert(driver.last == 8);
    routed.InitOutput(201, .01f, .01f);
    assert(driver.last == 52);
    assert(!Load(true, 215));
    assert(!Load(false, 0xffff));
    assert(!Load(false, 202, 2));
    assert(!Load(true, 201, 0, 50000));
    assert(!Load(false, 202, 0, 20007, true));
    assert(driver.owner == 0xffff);

    EnginePosition pos;
    pos.Synced = true;
    pos.PositionDot = 3600;
    pos.CalculatedTick = 0xfffff000;
    assert(Load(false, 303, 1));
    assert(driver.owner == 44 && driver.level);
    scheduler.Execute<tick_t, tick_t>(pos, true, .004f, 0.f);
    assert(driver.pulse.Timing == IETPUService::Mode::ConstantPulseWidth);
    const tick_t start = pos.CalculatedTick + 48000;
    assert(driver.pulse.On == start && driver.pulse.Off == start + 4000);
    pos.CalculatedTick += 48030;
    pos.Position = 172.908f;
    driver.capture = {start + 30, 0, 1};
    scheduler.Execute<tick_t, tick_t>(pos, true, .004f, 0.f);
    assert(driver.pulse.Off == start + 4030);
    scheduler.Execute<tick_t, tick_t>(pos, true, .105f, 0.f);
    assert(driver.pulse.Timing == IETPUService::Mode::RefreshDeadline);
    scheduler.Execute<tick_t, tick_t>(pos, false, .004f, 0.f);
    assert(driver.cancellations == 1);

    pos.CalculatedTick = 0xfffff000;
    pos.Position = 0;
    assert(Load(true, 201));
    assert(driver.owner == 52 && !driver.level);
    scheduler.Execute<tick_t, tick_t>(pos, true, .003f, 0.f, .0005f);
    assert(driver.pulse.Timing == IETPUService::Mode::PreciseTimestamp);
    const tick_t dwell = pos.CalculatedTick + 47000;
    assert(driver.pulse.On == dwell && driver.pulse.Off == dwell + 3000);
    assert(driver.pulse.MinimumWidth == 2500 && driver.pulse.MaximumWidth == 3500);
    driver.capture = {dwell + 800, 0, 1};
    scheduler.Execute<tick_t, tick_t>(pos, true, .003f, 0.f, .0005f);
    assert(driver.pulse.Off == dwell + 3300);
    scheduler.Execute<tick_t, tick_t>(pos, true, .003f, -10.f, .0005f);
    assert(driver.pulse.Off == dwell + 4300);
    driver.capture = {dwell + 800, dwell + 4300, 2};
    scheduler.Execute<tick_t, tick_t>(pos, true, .003f, 0.f, .0005f);
    assert(driver.pulse.On == dwell + 100000);
    pos.Synced = false;
    scheduler.Execute<tick_t, tick_t>(pos, true, .003f, 0.f, .0005f);
    assert(driver.cancellations == 2);
    interpreter.Clear();
    assert(driver.owner == 0xffff);
}
