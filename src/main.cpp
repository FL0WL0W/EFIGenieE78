#include "BootApi.hpp"
#include "MPC5xxx.h"
#include "E78System.h"
#include "UDSService.h"
#include "ServiceRegistry.h"
#include "EngineMain.h"
#include "CommunicationHandlers/CommunicationHandler_EFIGenie.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

using namespace MPC5xxx;
using namespace EFIGenie;
using namespace EmbeddedIOServices;
using namespace EmbeddedIOOperations;
using namespace OperationArchitecture;

namespace
{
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
OperationFactory _operationFactory;
GeneratorMap<Variable> _variableMap;
ServiceRegistry _serviceRegistry;
EngineMain<&_operationFactory, &_variableMap, &_serviceRegistry> _engineMain;

namespace
{
	constexpr std::size_t ConfigBlockSize = 0x20000U;
	constexpr std::uint32_t ConfigBlockSelect = 1U << 19U;
	std::uintptr_t pendingConfigAddress = 0U;
	std::uint8_t pendingConfigData[8];

	// A null data pointer selects erase; otherwise program one ECC doubleword.
	// Code and interrupt handlers reside outside the last RWW partition.
	bool ConfigFlashOperation(std::uintptr_t address, const std::uint8_t* data)
	{
		if (FLASH.MCR.B.PGM || FLASH.MCR.B.ERS || FLASH.MCR.B.EHV || !FLASH.MCR.B.DONE)
			return false;
		const std::uint32_t savedBIUCR = FLASH.BIUCR.R;
		const std::uint32_t savedHLR = FLASH.HLR.R;
		FLASH.BIUCR.B.IPFEN = 0U;
		FLASH.BIUCR.B.DPFEN = 0U;
		asm volatile("msync" ::: "memory");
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
		FLASH.BIUCR.B.BFEN = 0U;
		asm volatile("msync" ::: "memory");
		FLASH.BIUCR.B.BFEN = savedBIUCR & 1U;
		FLASH.BIUCR.R = savedBIUCR;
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
		bool equal = true, erased = true;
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

bool e78_write(void *destination, const void *data, size_t length) {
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

bool e78_quit() {
	_engineMain.Stop();
	return true;
}

bool e78_start() {
	if (!FlushConfigWrite())
		return false;
	size_t configSize = 0;
	_engineMain.Start(&_config, configSize);

	return true;
}

extern "C" int main()
{
	const auto* boot = mpc::GetBootApi();
	mpc::Word progress = 0;
	if (boot) boot->publishProgress(++progress);
	E78::E78System system;
	if (boot) boot->publishProgress(++progress);

	SIU.PCR[83U].R = 0x060CU; // CAN-A transmit
	SIU.PCR[84U].R = 0x0500U; // CAN-A receive
	const uint8_t canBusA = MPC5xxx::MPC5xxxFlexCAN2Service::Initialize(
			CAN_A,
			MPC5xxx::CANBaudRate::Kbps500,
			1U);
	isotpConsole = MPC5xxx::MPC5xxxFlexCAN2Service::Instance().GetISOTPService(
				  {0x600U, canBusA},
				  {0x608U, canBusA}, 
				  &system.TimerService);
	std::setvbuf(stdout, nullptr, _IONBF, 0);

	// Constructors configure interrupt-backed peripherals and publish their
	// service instances. Do not allow a pending peripheral interrupt inherited
	// from the bootloader to observe a partially constructed service object.
	// Timer calibration below requires interrupts, so enable them only after
	// the system, CAN transport, and diagnostic console are all ready.
	asm volatile("wrteei 1\n\tisync" ::: "memory");

	system.Initialize();
	if (boot) boot->publishProgress(++progress);
	_serviceRegistry.Register<IDigitalService>(&system.DigitalService);
	_serviceRegistry.Register<IAnalogService>(&system.AnalogService);
	_serviceRegistry.Register<ITimerService>(&system.TimerService);
	// _serviceRegistry.Register<IPwmService>(&system.PwmService);

	ICommunicationService* const isotp = MPC5xxx::MPC5xxxFlexCAN2Service::Instance().GetISOTPService(
				  {0x7E0U, canBusA},
				  {0x7E8U, canBusA},
				  &system.TimerService);
	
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
	E78::UDSService uds(
		*isotp,
		udsReadRegions,
		sizeof(udsReadRegions) / sizeof(udsReadRegions[0]),
		udsWriteRegions,
		sizeof(udsWriteRegions) / sizeof(udsWriteRegions[0]),
		WriteToFlash,
		boot ? RequestProgrammingReset : nullptr);


	CommunicationHandler_EFIGenie efiGenieHandler(&_variableMap, &system.TimerService, e78_write, e78_quit, e78_start, &_config);
	ICommunicationService* const efiGenieCommunicationService = MPC5xxx::MPC5xxxFlexCAN2Service::Instance().GetISOTPService(
				  {0x601U, canBusA},
				  {0x609U, canBusA},
				  &system.TimerService);
	efiGenieCommunicationService->RegisterReceiveCallBack([&efiGenieHandler](ICommunicationService* sendService, const void *data, size_t length){ 
		return efiGenieHandler.Receive(sendService, data, length); 
	});

	e78_start();
	if (boot) boot->publishProgress(++progress);

	const std::uint8_t alive = 0x01U;
	isotp->Send(&alive, 1U);
	unsigned loops = 0;
	while (true)
	{
		efiGenieHandler.SendSubscriptions();
		_engineMain.Loop();
		if (boot && (++loops & 63U) == 0U) boot->publishProgress(++progress);
	}
}
