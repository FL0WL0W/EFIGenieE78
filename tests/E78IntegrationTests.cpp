#include "EFIGenieProgram.h"
#include "CommunicationHandlers/CommunicationHandler_EFIGenie.h"
#include "InstructionImage.h"
#include "UDSService.h"
#include "CommunicationServiceShim.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace OperationArchitecture;
using namespace EmbeddedIOServices;
using namespace EmbeddedIOOperations;

namespace
{
    VariableMap variables;

    struct Timer final : ITimerService
    {
        tick_t now = 10;
        bool servicing = false;
        unsigned requests = 0;
        tick_t GetTick() override { return now; }
        tick_t GetTicksPerSecond() override { return 1000; }
        void ScheduleCallBack(tick_t tick) override
        {
            ++requests;
            if (!servicing && tick == now) Pump();
        }
        void Pump()
        {
            servicing = true;
            ReturnCallBack();
            servicing = false;
        }
        bool Empty() const { return PendingTaskCount() == 0; }
    };

    struct Digital final : IDigitalService
    {
        bool high = false;
        unsigned init = 0;
        unsigned attachments = 0;
        DigitalInterrupt interrupt;
        void InitPin(digitalpin_t, PinDirection) override { ++init; }
        void Write(digitalpin_t, bool state) override { high = state; }
        bool Read(digitalpin_t) override { return high; }
        void AttachInterrupt(digitalpin_t, ITimerService &clock, digital_interrupt_callback_t cb) override
        {
            ++attachments;
            interrupt = {clock, std::move(cb)};
        }
        void DetachInterrupt(digitalpin_t) override { interrupt = {}; }
    };

    struct CAN final : ICANService
    {
        CANIdentifier_t transmitId{};
        std::vector<uint8_t> response;
        void Send(CANIdentifier_t id, CANData_t data, uint8_t length, can_send_completion_callback_t) override
        {
            transmitId = id;
            response.assign(data.Data, data.Data + length);
        }
        unsigned Registrations() const { return _nextId; }
        size_t Listeners() const { return _receiveCallBackMap.size(); }
    };

    Timer timer;
    Digital digital;
    CAN can;
    constexpr ITimerService *timerService = &timer;
    constexpr IDigitalService *digitalService = &digital;
    constexpr ICANService *canService = &can;
    alignas(std::max_align_t) uint8_t state[4096];
    Interpreter interpreter(state, sizeof(state));
    using Services = EmbeddedIOOperationServices<&interpreter, timerService, digitalService, NoService<IAnalogService>, canService>;

    static_assert(!Binding::Persistent<Operation_CANWriteData<Services::CANService>>);
    static_assert(Binding::Persistent<ReluctorOperations::Operation_ReluctorUniversalMissingTeeth>);

    using Registry = EFIGenie::EFIGenieOperationRegistry<EmbeddedIOOperationServices<&interpreter>>;
    constexpr auto operations = Registry::Operations();
    static_assert(operations.size() == 10 && operations.back().Id == 40014);
    static_assert(operations[5].Id == 40009 && operations[6].Id == 40010);

    struct Image : InstructionImage
    {
        uint32_t variableCount;
        std::vector<uint32_t> config;

        explicit Image(uint32_t count) : variableCount(count) {}
        size_t bytes() const { return config.size() * sizeof(uint32_t); }

        void finish(uint32_t phases = 2)
        {
            const auto processor = EFIGenie::ProcessorDefinition::Native(EFIGenie::ProcessorDefinition::E78);
            config = {0, 0, EFIGenie::ConfigHeader::ProgramFormat, 0, variableCount,
                      static_cast<uint32_t>(operationIds.size())};
            std::memcpy(config.data(), &processor, sizeof(processor));
            config.insert(config.end(), operationIds.begin(), operationIds.end());
            config.push_back(phases);
            config.insert(config.end(), words.begin(), words.end());
            config[3] = bytes() - 16;
            config.push_back(CRC::CRC32(config.data(), bytes()));
        }
    };

    void VariableMetadata()
    {
        Image image(1);
        image.leaf(10001, Operation_GroupConfig<&interpreter>{0});
        image.finish();
        const auto headerWords = image.config.size();
        image.config.push_back(64);
        for (uint32_t i = 0; i < 16; ++i) image.config.push_back(0x01010101 * (i + 1));
        image.config.push_back(0); // Trailer CRC is checked when decompiling the binary.
        EFIGenie::CommunicationHandler_EFIGenie handler(&variables, &timer, {}, {}, {},
            image.config.data(), image.bytes(), EFIGenie::ProcessorDefinition::E78);
        std::vector<uint8_t> response;
        CommunicationServiceShim service([&](const void *data, size_t length) {
            const auto *bytes = static_cast<const uint8_t *>(data);
            response.assign(bytes, bytes + length);
        });
        auto request = [&](uint32_t page) {
            uint8_t command[5]{'m'};
            std::memcpy(command + 1, &page, sizeof(page));
            response.clear();
            assert(handler.Receive(&service, command, sizeof(command)) == sizeof(command));
            assert(response.size() == 65 && response[0] == 'm');
        };
        request(0);
        assert(!std::memcmp(response.data() + 1, &image.config[headerWords], 64));
        request(1);
        assert(response[1] == 16 && response[4] == 16 && response[5] == 0 && response[64] == 0);
        request(UINT32_MAX);
        assert(response[1] == 0 && response[64] == 0);
        reinterpret_cast<uint8_t *>(image.config.data())[3] ^= 0x80; // Opposite uint32 byte order.
        assert(!EFIGenie::ConfigHeader::ReadLayout(image.config.data(), image.bytes()));
        request(0);
        for (size_t i = 1; i < response.size(); ++i) assert(!response[i]);
    }

    void Diagnostics()
    {
        using Bytes = std::vector<uint8_t>;
        static CAN diagnosticCAN;
        static constexpr ICANService *diagnosticService = &diagnosticCAN;
        static ServiceRegistry registry;
        using DiagnosticServices = EmbeddedIOOperationServices<&interpreter, timerService, digitalService,
            NoService<IAnalogService>, diagnosticService, NoService<IPwmService>, &registry>;
        EFIGenie::EFIGenieProgram<&variables, DiagnosticServices> engine;

        static Bytes response;
        static CommunicationServiceShim platform([](const void *data, size_t bytes) {
            const auto *p = static_cast<const uint8_t *>(data);
            response.assign(p, p + bytes);
        });
        assert(registry.RegisterPlatform<ICommunicationService>(7, &platform));
        assert(!registry.RegisterPlatform<ICommunicationService>(7, &platform));
        auto *existing = diagnosticCAN.GetISOTPService({0x7e0, 0}, {0x7e8, 0}, timerService);
        E78::UDSService uds(*existing, nullptr, 0, nullptr, 0, nullptr, nullptr);
        assert(!registry.TryGet<ICommunicationService>(0));

        Image image(2);
        const auto init = image.openGroup(7);
        const auto channel = image.leaf(20033, Operation_CreateISOTPServiceConfig{1, {0x7e0, 0}, {0x7e8, 0}});
        image.leaf(40011, EFIGenie::Operation_CreateOBD2PIDResponderConfig{1, 1});
        image.leaf(40012, EFIGenie::Operation_CreateUDSDIDResponderConfig{1, 1});
        const auto secondPID = image.leaf(40011, EFIGenie::Operation_CreateOBD2PIDResponderConfig{2, 7});
        const auto platformPID = image.open(40009);
        image.append(EFIGenie::Operation_RegisterPIDConfig<&interpreter>{2, 0x0c, {}});
        image.constant(UINT8, uint8_t{42});
        image.close(platformPID);
        const auto pid = image.open(40009);
        image.append(EFIGenie::Operation_RegisterPIDConfig<&interpreter>{1, 0x0c, {}});
        image.package({0, 1, 2}, [&] { image.leaf(10012); });
        image.close(pid);
        const auto did = image.open(40010);
        image.append(EFIGenie::Operation_RegisterDIDConfig<&interpreter>{1, 0xf190, {}});
        const auto source = image.constant(UINT16, uint16_t{0x1234});
        image.close(did);
        image.close(init);
        image.finish(1);

        const uint8_t request[] = {1, 0x0c};
        auto check = [&](auto &runtime) {
            assert(runtime.InstanceCount() == 0);
            assert(diagnosticCAN.Listeners() == 1);
            assert(registry.TryGet<ICommunicationService>(1) == existing);
            std::vector<uint32_t> ids;
            registry.ForEachPlatform<ICommunicationService>([&](uint32_t id) { ids.push_back(id); });
            assert(ids == std::vector<uint32_t>{7});
            response.clear();
            assert(platform.Receive(request, sizeof(request)) == sizeof(request));
            assert(response.empty());
            runtime.Loop();
            assert(response == Bytes({0x41, 0x0c, 42}));
            *variables.Get(1) = uint16_t{1000};
            *variables.Get(2) = uint16_t{4};
            auto read = [&](CANData_t data) {
                diagnosticCAN.response.clear();
                diagnosticCAN.Receive({0x7e0, 0}, data, data.Data[0] + 1);
                assert(diagnosticCAN.response.empty());
                runtime.Loop();
                assert(diagnosticCAN.transmitId.CANIdentifier == 0x7e8);
                return diagnosticCAN.response;
            };
            // The built-in UDS handler runs first and still handles other service IDs.
            diagnosticCAN.Receive({0x7e0, 0}, {{2, 0x10, 0x01}}, 3);
            assert(diagnosticCAN.response == Bytes({3, 0x7f, 0x10, 0x12}));
            assert(read({{4, 1, 0x0c, 0x10, 0x01}}) == Bytes({4, 0x41, 0x0c, 0x0f, 0xa0}));
            assert(read({{2, 1, 0x0c}}) == Bytes({4, 0x41, 0x0c, 0x0f, 0xa0}));
            *variables.Get(1) = uint16_t{2000};
            assert(read({{2, 1, 0x0c}}) == Bytes({4, 0x41, 0x0c, 0x1f, 0x40}));
            assert(read({{3, 0x22, 0xf1, 0x90}}) == Bytes({5, 0x62, 0xf1, 0x90, 0x12, 0x34}));
            // Leave a request outstanding. It must not reach the next tune.
            assert(existing->Receive(request, sizeof(request)) == sizeof(request));
            runtime.Stop();
        };
        auto stopped = [&] {
            assert(registry.TryGet<ICommunicationService>(7) == &platform);
            assert(!registry.TryGet<ICommunicationService>(1));
            assert(!platform.Receive(request, sizeof(request)));
            assert(!existing->Receive(request, sizeof(request)));
            const uint8_t readDID[] = {0x22, 0xf1, 0x90};
            assert(!existing->Receive(readDID, sizeof(readDID)));
        };

        size_t consumed = 0;
        for (unsigned i = 0; i < 3; ++i)
        {
            assert(engine.Start(image.config.data(), image.bytes(), consumed));
            check(engine);
            stopped();
        }

        EFIGenie::EFIGenieProgram<&variables, DiagnosticServices> expander;
        Image expanderImage(2);
        expanderImage.operationIds = image.operationIds;
        const auto initEnd = init + image.at(init)->Size() / sizeof(uint32_t);
        expanderImage.words.insert(expanderImage.words.end(), image.words.begin() + init, image.words.begin() + initEnd);
        expanderImage.finish();
        assert(expander.Start(expanderImage.config.data(), expanderImage.bytes(), consumed));
        check(expander);
        stopped();

        auto reject = [&](size_t index, uint32_t value) {
            Image invalid = image;
            invalid.words[index] = value;
            invalid.finish(1);
            assert(!engine.Start(invalid.config.data(), invalid.bytes(), consumed));
            assert(!consumed && !engine.Running());
            stopped();
        };
        reject(channel + 1, 7);   // Platform ID collision.
        reject(secondPID + 1, 1); // Duplicate PID responder.
        reject(secondPID + 2, 9); // Missing transport.
        reject(did + 1, 2);       // Only a PID responder has ID 2.

        // A forwarded input is not a diagnostic result.
        image.words.resize(source);
        image.leaf(20007, uint16_t{4});
        image.close(did);
        image.close(init);
        image.finish(1);
        assert(!engine.Start(image.config.data(), image.bytes(), consumed));
        stopped();
    }

    void ProgramPhases()
    {
        Image image(4);
        auto inputs = image.openGroup(2);
        image.package({1}, [&]{ image.leaf(20002, Operation_DigitalPinReadConfig{1, 0, 0}); });
        image.package({4}, [&]{ image.leaf(20003, Operation_DigitalPinInterruptRecordConfig{2,0,0,8,0}); });
        image.close(inputs);
        image.package({2}, [&]{ image.constant(BOOLEAN, false); });
        auto loop = image.openGroup(2);
        image.package({2, 2, 1}, [&]{ image.leaf(10015); });
        image.package({2}, [&]{
            auto condition = image.open(10023);
            image.package({3}, [&]{ image.leaf(20009); });
            image.close(condition);
        });
        image.close(loop);
        constexpr auto phases = 3u | (1u << 2) | (2u << 4);
        image.finish(phases);

        EFIGenie::EFIGenieProgram<&variables, Services> runtime;
        size_t consumed = 0;
        for (int pass = 0; pass < 2; ++pass)
        {
            digital.high = false;
            const auto attachments = digital.attachments;
            assert(runtime.Start(image.config.data(), image.bytes(), consumed));
            assert(consumed == image.bytes() && digital.attachments == attachments + 1);
            assert(variables.Get(1)->Type == BOOLEAN && !bool(*variables.Get(2)));
            runtime.Loop();
            assert(variables.Get(3)->Type == VOID);
            digital.high = true;
            runtime.Loop();
            assert(tick_t(*variables.Get(3)) == timer.now);
            digital.high = false;
            ++timer.now;
            runtime.Loop();
            assert(tick_t(*variables.Get(3)) == timer.now && digital.attachments == attachments + 1);
            runtime.Stop();
            assert(!digital.interrupt && !runtime.StateBytes());
        }
        for (const auto invalid : {1u, 3u | (2u << 4), phases | (1u << 6)})
        {
            image.finish(invalid);
            assert(!runtime.Start(image.config.data(), image.bytes(), consumed));
            assert(!consumed && !runtime.Running() && !digital.interrupt);
        }
    }

    void Engine()
    {
        Image image(7);
        auto inputs = image.openGroup(5);
        image.package({1}, [&]{ image.leaf(20009); });
        image.package({2}, [&]{ image.constant(FLOAT, 0.1f); });
        size_t recorder;
        image.package({3}, [&]{
            recorder = image.leaf(20003, Operation_DigitalPinInterruptRecordConfig{1,0,0,16,0});
        });
        image.package({4}, [&]{
            auto rec = image.open(20012);
            image.append(Operation_RecordConfig<&interpreter>{0.01f,8,0});
            image.leaf(20009);
            image.close(rec);
        });
        auto rx = image.open(20015);
        image.append(Operation_CANReadDataConfig<&interpreter>{{12,0}});
        image.package({5,0}, [&]{
            auto parse = image.open(20017);
            image.append(uint8_t(1));
            image.append(Operation_CANParseData::Field{1,0,0,8,false,false,0});
            image.close(parse);
        });
        image.close(rx);
        image.close(inputs);
        image.package({2}, [&]{
            auto prime = image.open(40002);
            image.leaf(20007, uint16_t(4));
            image.close(prime);
        });
        const auto finalPackage = image.words.size();
        image.package({6,1}, [&]{ image.leaf(20011); });
        image.finish(0x27);
        EFIGenie::EFIGenieProgram<&variables, Services> engine;
        size_t consumed = 0;
        size_t stateBytes = 0;
        for (int i = 0; i < 100; ++i)
        {
            assert(engine.Start(image.config.data(), image.bytes(), consumed));
            assert(engine.Running() && consumed == image.bytes() && digital.high && digital.interrupt);
            assert(can.Listeners() == 1);
            if (!i) stateBytes = engine.StateBytes();
            assert(engine.StateBytes() == stateBytes && engine.StateCapacity() == sizeof(state));
            const auto inState = [&](const void *data, size_t bytes) {
                const auto offset = reinterpret_cast<uintptr_t>(data) - reinterpret_cast<uintptr_t>(state);
                return offset < stateBytes && bytes <= stateBytes - offset;
            };
            assert(inState(variables.Get(1), 7 * sizeof(Variable)));
            const Record<bool> edges = *variables.Get(3);
            const Record<float> samples = *variables.Get(4);
            assert(inState(edges.Frames, 16 * sizeof(Frame<bool>)));
            assert(inState(samples.Frames, 8 * sizeof(Frame<float>)));
            for (size_t j = 0; j < edges.Length; ++j) assert(!edges.Frames[j].Valid);
            for (size_t j = 0; j < samples.Length; ++j) assert(!samples.Frames[j].Valid);
            digital.interrupt();
            assert(edges.Frames[1].Valid && edges.Frames[1].Tick == timer.now);
            can.Receive({12,0}, {{0}}, 1);
            engine.Loop();
            assert(variables.Get(5)->Type == FLOAT && float(*variables.Get(5)) == 0);
            can.Receive({12,0}, {{42}}, 1);
            timer.now += 10;
            timer.Pump();
            engine.Loop();
            assert(float(*variables.Get(5)) == 42);
            assert(float(*variables.Get(6)) == timer.now / 1000.f);
            Record<float> record = *variables.Get(4);
            assert(record.Frames[record.Last].Valid && record.Frames[record.Last].State == timer.now);
            engine.Stop();
            engine.Stop();
            assert(!engine.StateBytes());
            assert(!engine.Running() && !variables.Get(1) && !digital.high && !digital.interrupt && !can.Listeners());
            timer.now += 100;
            timer.Pump();
            assert(timer.Empty());
        }
        // A malformed final package must fail before any earlier root starts.
        const auto initializations = digital.init;
        const auto attachments = digital.attachments;
        const auto registrations = can.Registrations();
        const auto requests = timer.requests;
        assert(!engine.Start(image.config.data(), image.bytes()-1, consumed));
        image.config.back() ^= 1;
        assert(!engine.Start(image.config.data(), image.bytes(), consumed));
        // A valid instruction can request more frames than fit on this board.
        Image oversized = image;
        const Operation_DigitalPinInterruptRecordConfig large{1, 0, 0, UINT16_MAX, 0};
        std::memcpy(&oversized.words[recorder + 1], &large, sizeof(large));
        oversized.finish(0x27);
        assert(!engine.Start(oversized.config.data(), oversized.bytes(), consumed));
        assert(!engine.StateBytes() && !variables.Get(1) && !digital.interrupt);

        image.words[finalPackage + 3] = 99; // Second variable ID.
        image.finish(0x27);
        assert(!engine.Start(image.config.data(), image.bytes(), consumed));
        assert(!consumed && !variables.Get(1) && digital.init == initializations && !digital.interrupt);
        assert(digital.attachments == attachments && can.Registrations() == registrations);
        assert(timer.requests == requests && !engine.InstanceCount());
    }

    void Expander()
    {
        Image image(5);
        auto root = image.openGroup(5);
        image.package({1}, [&]{ image.constant(FLOAT, 0.5f); });
        image.package({2,1,1}, [&]{
            auto t = image.open(10002);
            image.append(std::array<uint8_t,4>{2,2,FLOAT,0});
            image.append(std::array<float,8>{0,1,0,1,1,2,3,4});
            image.close(t);
        });
        image.package({3,2}, [&]{
            auto p = image.open(10004);
            image.append(-10.f); image.append(10.f); image.append(uint8_t(2));
            image.append(1.f); image.append(2.f);
            image.close(p);
        });
        image.package({4}, [&]{ image.constant(UINT8, uint8_t{2}); });
        image.package({5, 4, 3, 1, 1}, [&]{
            image.leaf(40008, EFIGenie::Operation_InjectorDeadTimeConfig{0.0f});
        });
        image.close(root);
        image.finish();
        EFIGenie::EFIGenieProgram<&variables, Services> runtime;
        size_t consumed;
        assert(runtime.Start(image.config.data(), image.bytes(), consumed));
        runtime.Loop();
        assert(float(*variables.Get(2)) == 2.5f && float(*variables.Get(3)) == 6);
        assert(float(*variables.Get(5)) == 6.5f);
        assert(runtime.InstanceCount() == 0);
        runtime.Stop();
    }
}

int main()
{
    VariableMetadata();
    ProgramPhases();
    Expander();
    Diagnostics();
    Engine();
    std::puts("E78 diagnostics, expander and 100 engine restarts passed");
}
