#include "Operations/EFIGenieOperationRegistry.h"
#include "EmbeddedIOOperationServices.h"
#include "E78DigitalService.h"
#include "MPC5xxxETPUDigitalService.h"
#include "MPC5xxxETPUPwmService.h"
#include "InstructionImage.h"
#include <cassert>
#include <limits>

using namespace EmbeddedIOServices;
using namespace OperationArchitecture;
using namespace EFIGenie;
using namespace EmbeddedIOOperations;
using namespace MPC5xxx;

namespace
{
    struct Timer : ITimerService
    {
        tick_t now = 0;
        tick_t GetTick() override { return now; }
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
        Edges next[MaxFollowing]{};
        unsigned following = 0;
        unsigned capacity = 0;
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
        bool Acquire(uint16_t channel, bool inverted, unsigned depth) override
        {
            assert(last == channel && level == inverted);
            if (owner != 0xffff) return false;
            capacity = depth;
            owner = channel;
            capture = {};
            return true;
        }
        void Release(uint16_t channel) override { assert(owner == channel); owner = 0xffff; }
        Capture Captures(uint16_t channel) const override { assert(owner == channel); return capture; }
        bool Schedule(uint16_t channel, uint32_t sequence, const Pulse &p,
                      const Edges *edges, unsigned count) override
        {
            assert(owner == channel && sequence == capture.Sequence);
            assert(count <= capacity && capacity <= MaxFollowing);
            following = count;
            for (unsigned i = 0; i < count; ++i) next[i] = edges[i];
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

    bool Load(bool ignition, uint16_t pin, uint8_t flags = 0, uint32_t child = 20007,
              bool duplicate = false, std::initializer_list<float> angles = {180.f})
    {
        interpreter.Clear();
        image = {};
        Root roots[2]{};
        for (int i = 0; i < (duplicate ? 2 : 1); ++i)
        {
            auto parent = image.open(ignition ? 40006 : 40007);
            if (ignition)
            {
                image.append(Operation_EngineScheduleIgnitionConfig<&interpreter>{uint32_t(angles.size())});
                for (float angle : angles) image.append(angle);
            }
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
    const auto injection = [&](bool enable) { return scheduler.Execute<tick_t, tick_t>(pos, enable, .004f, 0.f); };
    const auto none = std::make_tuple(0u, 0u);
    assert(injection(true) == none);
    assert(driver.pulse.Timing == IETPUService::Mode::ConstantPulseWidth);
    const tick_t start = pos.CalculatedTick + 48000;
    assert(driver.pulse.On == start && driver.pulse.Off == start + 4000);
    pos.CalculatedTick += 48030;
    pos.Position = 172.908f;
    driver.capture = {start + 30, 0, 1};
    assert(injection(true) == none);
    assert(driver.pulse.Off == start + 4030);
    scheduler.Execute<tick_t, tick_t>(pos, true, .105f, 0.f);
    assert(driver.pulse.Timing == IETPUService::Mode::RefreshDeadline);
    assert(injection(false) == none);
    // A continuous pulse ended after another TCR1 wrap, after cancellation.
    driver.capture = {start + 30 + 0x10000000, start + 0x10001000, 2};
    const auto previous = std::make_tuple(start + 30, start + 0x10001000);
    assert(injection(false) == previous);
    driver.capture.Off += 0x10000000;
    assert(injection(false) == previous);
    assert(driver.cancellations == 1);

    pos.CalculatedTick = 0xfffff000;
    pos.Position = 0;
    assert(Load(true, 201));
    assert(driver.owner == 52 && !driver.level);
    const auto ignition = [&] { return scheduler.Execute<tick_t, tick_t>(pos, true, .003f, 0.f, .0005f); };
    assert(ignition() == none);
    assert(driver.pulse.Timing == IETPUService::Mode::PreciseTimestamp);
    const tick_t dwell = pos.CalculatedTick + 47000;
    assert(driver.pulse.On == dwell && driver.pulse.Off == dwell + 3000);
    assert(driver.capacity == 1 && driver.following == 1);
    assert(driver.next[0].On == dwell + 100000 && driver.next[0].Off == dwell + 103000);
    assert(driver.pulse.MinimumWidth == 2500 && driver.pulse.MaximumWidth == 3500);
    driver.capture = {dwell + 800, 0, 1};
    scheduler.Execute<tick_t, tick_t>(pos, true, .003f, 0.f, .0005f);
    assert(driver.pulse.Off == dwell + 3300);
    scheduler.Execute<tick_t, tick_t>(pos, true, .003f, -10.f, .0005f);
    assert(driver.pulse.Off == dwell + 4300);
    driver.capture = {dwell + 800, dwell + 4300, 2, dwell + 800};
    const auto spark = std::make_tuple(dwell + 800, dwell + 4300);
    assert(ignition() == spark);
    assert(driver.pulse.On == dwell + 100000);
    driver.capture = {dwell + 100000, dwell + 4300, 3, dwell + 800};
    assert(ignition() == spark);
    pos.Synced = false;
    assert(ignition() == spark);
    assert(driver.cancellations == 2);
    assert(!Load(true, 201, 0, 20007, false, {}));
    assert(!Load(true, 201, 0, 20007, false, {180, 180}));
    assert(!Load(true, 201, 0, 20007, false, {360, 0}));
    assert(!Load(true, 201, 0, 20007, false, {720}));
    assert(!Load(true, 201, 0, 20007, false, {std::numeric_limits<float>::quiet_NaN()}));
    assert(!Load(true, 201, 0, 20007, true));
    assert(!Load(true, 201, 0, 20007, false, {0, 20, 40, 60, 80, 100, 120, 140, 160}));
    assert(driver.owner == 0xffff);

    // 100 ticks/degree. The first dwell crosses timer wrap.
    const tick_t origin = 0xfffff000;
    pos.Synced = true;
    pos.Sequential = true;
    pos.PositionDot = 10000;
    pos.Position = 0;
    timer.now = pos.CalculatedTick = origin;
    const auto &run = ignition;
    assert(Load(true, 201, 0, 20007, false, {60, 420}));
    run();
    assert(driver.capacity == 1 && driver.following == 1);
    assert(driver.pulse.On == origin + 3000 && driver.pulse.Off == origin + 6000);
    assert(driver.next[0].On == origin + 39000 && driver.next[0].Off == origin + 42000);
    pos.Sequential = false;
    run();
    assert(driver.following == 1 && driver.next[0].Off == origin + 42000);

    assert(Load(true, 201, 0, 20007, false, {60, 150, 240, 330, 420, 510, 600, 690}));
    for (const bool sequential : {false, true})
    {
        pos.Sequential = sequential;
        run();
        assert(driver.capacity == 4 && driver.following == 4);
        assert(driver.pulse.On == origin + 3000 && driver.pulse.Off == origin + 6000);
        for (unsigned i = 0; i < driver.following; ++i)
        {
            assert(driver.next[i].On == origin + 12000 + i * 9000);
            assert(driver.next[i].Off == origin + 15000 + i * 9000);
        }
    }
    // No foreground execution until the third dwell is already in progress.
    driver.capture = {origin + 21000, origin + 15000, 5, origin + 12000};
    timer.now = pos.CalculatedTick = origin + 22000;
    pos.Position = 220;
    assert(run() == std::make_tuple(origin + 12000, origin + 15000));
    assert(driver.pulse.On == origin + 21000 && driver.pulse.Off == origin + 24000);
    assert(driver.next[0].On == origin + 30000 && driver.next[3].Off == origin + 60000);
    scheduler.Execute<tick_t, tick_t>(pos, true, .003f, 10.f, .0005f);
    assert(driver.pulse.Off == origin + 23500 && driver.next[0].Off == origin + 32000);
    driver.capture = {origin + 21000, origin + 23500, 6, origin + 21000};
    timer.now = origin + 30300;
    assert(run() == std::make_tuple(origin + 21000, origin + 23500));
    assert(driver.pulse.On == timer.now && driver.pulse.Off == origin + 33000);
    timer.now = origin + 30600;
    run();
    assert(driver.pulse.On == origin + 39000 && driver.pulse.Off == origin + 42000);
    const auto cancels = driver.cancellations;
    pos.Synced = false;
    run();
    assert(driver.cancellations == cancels + 1);

    // Uneven spacing and different numbers of phases in crank-only mode.
    pos.Synced = true;
    pos.Position = 0;
    timer.now = pos.CalculatedTick = 1000;
    assert(Load(true, 201, 0, 20007, false, {60, 220, 455, 520}));
    run();
    assert(driver.following == 3 && driver.capacity == 4);
    assert(driver.pulse.Off == 7000 && driver.next[0].Off == 23000 &&
           driver.next[1].Off == 46500 && driver.next[2].Off == 53000);
    pos.Sequential = false;
    run();
    assert(driver.following == 4 && driver.next[0].Off == 10500);
    assert(driver.next[1].Off == 17000 && driver.next[2].Off == 23000);
    timer.now += 36000;
    run();
    assert(driver.cancellations == cancels + 2);
    // A skipped pulse, a captured edge at zero and a wrapped sequence.
    assert(Load(false, 303));
    assert(injection(true) == none);
    driver.capture = {0xfffffff0, 0, 0x7ffffe};
    assert(injection(false) == std::make_tuple(0xfffffff0u, 0u));
    driver.capture = {3000, 7000, 0};
    assert(injection(false) == std::make_tuple(3000u, 7000u));
    interpreter.Clear();
    assert(driver.owner == 0xffff);
}
