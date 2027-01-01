#include "BootApi.hpp"
#include "MPC5xxx.h"
#include "MPC5xxxSystemClockService.h"
#include "E78System.h"
#include "UDSService.h"
#include "CircularBuffer.h"
#include "EFIGenieProgram.h"
#include "CommunicationHandlers/CommunicationHandler_EFIGenie.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace MPC5xxx;
using namespace EFIGenie;
using namespace EmbeddedIOServices;
using namespace EmbeddedIOOperations;
using namespace OperationArchitecture;

namespace
{
	template<class Base, MPC5xxx::IETPUService *const &service>
	struct E78Services : Base
	{
		static constexpr MPC5xxx::IETPUService *const &ETPUService = service;
		static uint16_t ETPUChannel(uint16_t pin) { return E78::ETPUChannel(pin); }
	};

	// Register the rates supplied by BootloaderMPC before any peripheral
	// constructors run. On MPC5566 the peripheral and system clocks match.
	class BootClockService final : public MPC5xxxSystemClockService
	{
	public:
		explicit BootClockService(const volatile mpc::BootApi& boot)
			: _referenceHz(boot.referenceClockHz), _systemHz(boot.systemClockHz) {}

	private:
		const std::uint32_t _referenceHz;
		const std::uint32_t _systemHz;

		bool ReadyImplementation() const override { return _referenceHz && _systemHz; }
		std::uint32_t GetExternalCrystalFrequencyImplementation() const override { return _referenceHz; }
		std::uint32_t SystemClockHzImplementation() const override { return _systemHz; }
		std::uint32_t PeripheralClockHzImplementation() const override { return _systemHz; }
	};

	void RequestProgrammingReset()
	{
		if (const auto* boot = mpc::GetBootApi())
		{
			asm volatile("wrteei 0" ::: "memory");
			boot->requestProgrammingMode();
			asm volatile("msync" ::: "memory");
			SIU.SRCR.R = 0x80000000U;
			asm volatile("msync" ::: "memory");
			for (;;) asm volatile("" ::: "memory");
		}
	}
}

extern "C" __attribute__((weak)) bool WriteToFlash(
	std::uint32_t address,
	const std::uint8_t* data,
	std::size_t length)
{
	(void)address;
	(void)data;
	(void)length;
	return false;
}

ICommunicationService* isotpConsole = nullptr;
char line[16384];
std::size_t linelength = 0;
extern "C" int write(int file, const void* data, std::size_t length)
{
	if((file != 1 && file != 2) || data == nullptr || isotpConsole == nullptr)
		return -1;
	for(std::size_t i = 0; i < length; i++)
	{
		line[linelength++] = static_cast<const char*>(data)[i];
		if(static_cast<const char*>(data)[i] == '\n' || linelength >= sizeof(line))
		{
			if(isotpConsole->Ready())
			{
				isotpConsole->Send(line, linelength);
				linelength = 0;
			}
		}
	}
	return static_cast<int>(length);
}

extern uint32_t _config;
VariableMap _variableMap;

namespace
{
	constexpr std::size_t ConfigBlockSize = 0x20000U;
	constexpr std::uint32_t ConfigBlockSelect = 1U << 19U;
	std::uintptr_t pendingConfigAddress = 0U;
	std::uint8_t pendingConfigData[8];

	// MPC5566 requires 32-bit BIUCR writes from outside flash (RM 13.3.2.8).
	__attribute__((section(".ramfunc"), noinline))
	void WriteFlashControl(std::uint32_t value)
	{
		FLASH.BIUCR.R = value;
		asm volatile("msync" ::: "memory");
	}

	// A null data pointer selects erase; otherwise program one ECC doubleword.
	// Code and interrupt handlers reside outside the last RWW partition.
	bool ConfigFlashOperation(std::uintptr_t address, const std::uint8_t* data)
	{
		if (FLASH.MCR.B.PGM || FLASH.MCR.B.ERS || FLASH.MCR.B.EHV || !FLASH.MCR.B.DONE)
			return false;
		const std::uint32_t savedBIUCR = FLASH.BIUCR.R;
		const std::uint32_t savedHLR = FLASH.HLR.R;
		constexpr std::uint32_t PrefetchMask = 0xF0U; // DPFEN and IPFEN
		constexpr std::uint32_t BufferEnable = 1U;
		const std::uint32_t suspended = savedBIUCR & ~PrefetchMask;
		WriteFlashControl(suspended);
		FLASH.HLR.R = 0xB2B22222U;
		FLASH.HLR.B.HBLOCK &= ~ConfigBlockSelect;
		volatile std::uint32_t* const destination = reinterpret_cast<volatile std::uint32_t*>(address);
		if (data == nullptr)
		{
			FLASH.MCR.B.ERS = 1U;
			FLASH.LMSR.R = 0U;
			FLASH.HSR.R = ConfigBlockSelect;
			*destination = 0xFFFFFFFFU;
		}
		else
		{
			FLASH.MCR.B.PGM = 1U;
			asm volatile("msync" ::: "memory");
			for (std::size_t word = 0; word < 2; ++word)
			{
				const auto* bytes = data + word * 4U;
				destination[word] = (std::uint32_t(bytes[0]) << 24U) |
					(std::uint32_t(bytes[1]) << 16U) | (std::uint32_t(bytes[2]) << 8U) | bytes[3];
			}
		}
		asm volatile("msync" ::: "memory");
		FLASH.MCR.B.EHV = 1U;
		asm volatile("msync" ::: "memory");
		while (!FLASH.MCR.B.DONE) {}
		const bool success = FLASH.MCR.B.PEG;
		FLASH.MCR.B.EHV = 0U;
		asm volatile("msync" ::: "memory");
		FLASH.MCR.B.PGM = 0U;
		FLASH.MCR.B.ERS = 0U;
		FLASH.HSR.R = 0U;
		asm volatile("msync" ::: "memory");
		FLASH.HLR.B.HBLOCK = savedHLR & 0x0FFFFFFFU;
		// Invalidate stale lines and restore the buffers before prefetch.
		WriteFlashControl(suspended & ~BufferEnable);
		if (savedBIUCR & BufferEnable)
			WriteFlashControl(suspended);
		WriteFlashControl(savedBIUCR);
		// Discard cached config reads as well as the flash controller buffers.
		const std::uintptr_t end = address + (data == nullptr ? ConfigBlockSize : 8U);
		for (std::uintptr_t line = address & ~std::uintptr_t(31U); line < end; line += 32U)
			asm volatile("dcbi 0, %0" :: "r"(line) : "memory");
		asm volatile("msync\n\tisync" ::: "memory");
		return success;
	}

	bool FlushConfigWrite()
	{
		if (!pendingConfigAddress)
			return true;
		const auto* current = reinterpret_cast<const volatile std::uint8_t*>(pendingConfigAddress);
		bool equal = true;
		bool erased = true;
		for (std::size_t i = 0; i < 8U; ++i)
		{
			equal = equal && current[i] == pendingConfigData[i];
			erased = erased && current[i] == 0xFFU;
		}
		// Rewriting an ECC doubleword is unsafe, even for a 1-to-0 change.
		if (!equal && (!erased || !ConfigFlashOperation(pendingConfigAddress, pendingConfigData)))
			return false;
		pendingConfigAddress = 0U;
		return true;
	}
}

bool WriteTune(void *destination, const void *data, size_t length) {
	std::uintptr_t address = reinterpret_cast<std::uintptr_t>(destination);
	const std::uintptr_t config = reinterpret_cast<std::uintptr_t>(&_config);
	if (address < config || address >= config + ConfigBlockSize || length > config + ConfigBlockSize - address)
		return false;
	if (!length)
		return true;
	if (address == config)
	{
		if (!ConfigFlashOperation(config, nullptr))
			return false;
		pendingConfigAddress = 0U;
	}
	const auto* bytes = static_cast<const std::uint8_t*>(data);
	while (length)
	{
		const std::uintptr_t aligned = address & ~std::uintptr_t(7U);
		if (pendingConfigAddress != aligned)
		{
			if (!FlushConfigWrite())
				return false;
			pendingConfigAddress = aligned;
			const auto* current = reinterpret_cast<const volatile std::uint8_t*>(aligned);
			for (std::size_t i = 0; i < 8U; ++i)
				pendingConfigData[i] = current[i];
		}
		const std::size_t offset = address - aligned;
		const std::size_t count = length < 8U - offset ? length : 8U - offset;
		for (std::size_t i = 0; i < count; ++i)
			pendingConfigData[offset + i] = bytes[i];
		address += count;
		bytes += count;
		length -= count;
		// Keep an incomplete tail for the next request (the editor sends 52 bytes).
		if (offset + count == 8U && !FlushConfigWrite())
			return false;
	}
	return true;
}

namespace
{
    // CAN receive callbacks traverse the registration map. Leave the timer
    // interrupt enabled while changing CAN registrations and retiring tasks.
    struct PauseCAN
    {
        uint32_t low = CAN_A.IMRL.R;
        uint32_t high = CAN_A.IMRH.R;
        PauseCAN() { CAN_A.IMRL.R = 0; CAN_A.IMRH.R = 0; asm volatile("mbar" ::: "memory"); }
        ~PauseCAN() { CAN_A.IMRH.R = high; CAN_A.IMRL.R = low; asm volatile("mbar" ::: "memory"); }
    };
}

extern "C" int main()
{
	const auto* boot = mpc::GetBootApi();
	if (!boot)
		std::abort();
	const BootClockService clocks(*boot);
	if (!MPC5xxxSystemClockService::Ready())
		std::abort();

	mpc::Word progress = 0;
	boot->publishProgress(++progress);
	static E78::E78System system;
	static constexpr ITimerService *timerService = &system.TimerService;
	static constexpr IDigitalService *digitalService = &system.DigitalService;
	static constexpr IAnalogService *analogService = &system.AnalogService;
	static constexpr ICANService *canService = &MPC5xxx::MPC5xxxFlexCAN2Service::Instance();
	extern unsigned char __STATE_START[], __STATE_END[];
	static Interpreter interpreter(__STATE_START,
	    reinterpret_cast<uintptr_t>(__STATE_END) - reinterpret_cast<uintptr_t>(__STATE_START));
	static constexpr IPwmService *pwmService = &system.PwmService;
	static constexpr IETPUService *etpuService = &system.ETPUService;
	using Services = E78Services<EmbeddedIOOperationServices<&interpreter, timerService,
		digitalService, analogService, canService, pwmService>, etpuService>;
	boot->publishProgress(++progress);

	SIU.PCR[83U].R = 0x060CU; // CAN-A transmit
	SIU.PCR[84U].R = 0x0500U; // CAN-A receive
	const uint8_t canBusA = MPC5xxx::MPC5xxxFlexCAN2Service::Initialize(
			CAN_A,
			MPC5xxx::CANBaudRate::Kbps500,
			1U);
	isotpConsole = canService->GetISOTPService(
				  {0x600U, canBusA},
				  {0x608U, canBusA}, 
				  timerService);
	std::setvbuf(stdout, nullptr, _IONBF, 0);

	// Constructors configure interrupt-backed peripherals and publish their
	// service instances. Do not allow a pending peripheral interrupt inherited
	// from the bootloader to observe a partially constructed service object.
	// Timer calibration below requires interrupts, so enable them only after
	// the system, CAN transport, and diagnostic console are all ready.
	asm volatile("wrteei 1\n\tisync" ::: "memory");

	if (!system.Initialize())
	{
		std::puts("[E78] eTPU initialization failed");
		return 1;
	}
	boot->publishProgress(++progress);

	ICommunicationService* const isotp = canService->GetISOTPService(
				  {0x7E0U, canBusA},
				  {0x7E8U, canBusA},
				  timerService);
	
	extern unsigned char __boot_contract_end[], __APPLICATION_SRAM_END[];
	const auto ramStart = reinterpret_cast<std::uint32_t>(__boot_contract_end);
	const auto ramSize = reinterpret_cast<std::uint32_t>(__APPLICATION_SRAM_END) - ramStart;
	const E78::UDSMemoryRegion udsReadRegions[] = {
		{0x00000000U, 0x00300000U, true},
		{0x00FFFC00U, 0x00000400U, true},
		{ramStart, ramSize, false},
	};
	const E78::UDSMemoryRegion udsWriteRegions[] = {
		{reinterpret_cast<uint32_t>(&_config), 0x00020000U, true},
		{ramStart, ramSize, false},
	};
	// ISO-TP delivers from the CAN interrupt. A request can stop the tune,
	// erase its flash or start a new one. Run it only between program iterations.
	struct Request
	{
		ICommunicationService *reply;
		void *data;
		size_t size;
	};
	CircularBuffer<Request, 4> requests;
	const auto queueRequest = [&requests](ICommunicationService *reply, const void *data, size_t size) {
		if (!size) return size_t{0};
		Request request{reply, std::malloc(size), size};
		if (request.data)
		{
			std::memcpy(request.data, data, size);
			if (requests.Push(request)) return size;
			std::free(request.data);
		}
		if (reply->Ready())
		{
			const auto service = *static_cast<const uint8_t *>(data);
			const uint8_t nack[] = {service, 21};
			reply->Send(nack, sizeof(nack));
		}
		return size;
	};
	E78::UDSService uds(
		*isotp,
		udsReadRegions,
		sizeof(udsReadRegions) / sizeof(udsReadRegions[0]),
		udsWriteRegions,
		sizeof(udsWriteRegions) / sizeof(udsWriteRegions[0]),
		WriteToFlash,
		RequestProgrammingReset);

	static EFIGenieProgram<&_variableMap, Services> program;

	auto writeTune = [](void *destination, const void *data, size_t length) {
		// The active interpreter and its callbacks read this block directly.
		return !program.Running() && WriteTune(destination, data, length);
	};
	auto stopTune = [] {
		PauseCAN guard;
		program.Stop();
		system.ETPUService.StopPWM();
		return true;
	};
	auto startTune = [] {
		if (!FlushConfigWrite())
			return false;
		PauseCAN guard;
		program.Stop();
		if (!system.MPCAnalogService.ResetPins())
			return false;
		size_t configSize = 0;
		if (!program.Start(&_config, ConfigBlockSize, configSize, EFIGenie::ProcessorDefinition::E78))
			return false;
		if (system.MPCAnalogService.PinInitializationFailed())
		{
			program.Stop();
			system.ETPUService.StopPWM();
			return false;
		}
		return true;
	};
	CommunicationHandler_EFIGenie efiGenieHandler(&_variableMap, timerService, writeTune, stopTune, startTune, &_config, ConfigBlockSize, EFIGenie::ProcessorDefinition::E78);
	ICommunicationService* const efiGenieCommunicationService = canService->GetISOTPService(
				  {0x601U, canBusA},
				  {0x609U, canBusA},
				  timerService);
	efiGenieCommunicationService->RegisterReceiveCallBack(queueRequest);

	startTune();
	boot->publishProgress(++progress);

	const std::uint8_t alive = 0x01U;
	isotp->Send(&alive, 1U);
	unsigned loops = 0;
	while (true)
	{
		Request request;
		if (requests.Pop(request))
		{
			efiGenieHandler.Receive(request.reply, request.data, request.size);
			std::free(request.data);
		}
		efiGenieHandler.SendSubscriptions();
		program.Loop();
		if ((++loops & 63U) == 0U) boot->publishProgress(++progress);
	}
}
