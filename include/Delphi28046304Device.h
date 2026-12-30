#ifndef DELPHI28046304DEVICE_H
#define DELPHI28046304DEVICE_H

#include "ISPIService.h"
#include "IDigitalService.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace E78
{
	using Delphi28046304ResponseCallback = std::function<void(
		const std::uint16_t* words,
		std::size_t wordCount)>;

	/**
	 * @brief Protocol operations for the Delphi 28046304 C2MIO ASIC.
	 *
	 * Response words are valid only for the duration of the callback. The
	 * watchdog service owns protocol state but no clock; its caller determines
	 * the service cadence.
	 */
	class Delphi28046304Device final : public EmbeddedIOServices::IDigitalService
	{
	private:
		static constexpr std::size_t MaximumWords = 19U;
		static constexpr std::size_t TransferSlotCount = 8U;
		struct TransferSlot
		{
			std::uint8_t Transmit[MaximumWords * 2U] = {};
			std::uint8_t Receive[MaximumWords * 2U] = {};
			volatile bool InUse = false;
		};

		EmbeddedIOServices::ISPIService& _service;
		TransferSlot _transferSlots[TransferSlotCount] = {};
		std::uint16_t _rotatingDiagnosticCommand = 0x011FU;
		std::uint16_t _rotatingDiagnosticValue = 0x0000U;
		std::uint32_t _discreteOutputs = 0U;
		std::uint8_t _watchdogStartupStage = 0U;
		std::uint8_t _diagnosticPass = 0U;
		std::uint8_t _heartbeatPass = 0U;
		bool _rotatingDiagnosticPending = false;

		static std::uint16_t EncodeProtectedDiagnosticBits(
			std::uint16_t response);
		bool QueueRotatingDiagnostic();
		void UpdateRotatingDiagnostic(
			const std::uint16_t* response,
			std::size_t wordCount);

	public:
		static constexpr std::size_t MaximumTransferLength =
			MaximumWords * sizeof(std::uint16_t);

		explicit Delphi28046304Device(
			EmbeddedIOServices::ISPIService& service)
			: _service(service) {}

		// Digital pins 9-11 select the cached discrete output bits. Initialization
		// and interrupts have no hardware action for these output-only channels.
		void InitPin(EmbeddedIOServices::digitalpin_t,
			EmbeddedIOServices::PinDirection) override {}
		bool Read(EmbeddedIOServices::digitalpin_t pin) override;
		void Write(EmbeddedIOServices::digitalpin_t pin, bool value) override;
		void AttachInterrupt(EmbeddedIOServices::digitalpin_t,
			EmbeddedIOServices::ITimerService &, EmbeddedIOServices::digital_interrupt_callback_t) override {}
		void DetachInterrupt(EmbeddedIOServices::digitalpin_t) override {}

		bool Transfer(
			const std::uint16_t* transmit,
			std::size_t wordCount,
			Delphi28046304ResponseCallback responseCallback = nullptr);

		bool RequestIdentification(
			Delphi28046304ResponseCallback responseCallback = nullptr);
		bool SendRevision4Configuration(
			Delphi28046304ResponseCallback responseCallback = nullptr);
		bool RequestDiagnostic(
			Delphi28046304ResponseCallback responseCallback = nullptr);
		bool RequestStatus(
			std::uint16_t controlWord,
			Delphi28046304ResponseCallback responseCallback = nullptr);
		bool WriteDiscreteOutput(std::uint8_t bit, bool value);
		bool ReadDiscreteOutput(std::uint8_t bit) const;
		bool ConfigureChannelGroups(
			Delphi28046304ResponseCallback responseCallback = nullptr);
		bool SendCommand(
			std::uint16_t command,
			std::uint16_t value,
			Delphi28046304ResponseCallback responseCallback = nullptr);

		void ServiceWatchdog();
	};
}

#endif
