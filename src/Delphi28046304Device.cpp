#include "Delphi28046304Device.h"

namespace E78
{
	std::uint16_t Delphi28046304Device::EncodeProtectedDiagnosticBits(
		std::uint16_t response)
	{
		response &= 0x003FU;
		const bool allLowFiveBitsSet = (response & 0x001FU) == 0x001FU;
		const bool bit4EqualsBit5 =
			((response >> 4U) & 1U) == ((response >> 5U) & 1U);
		const std::uint16_t protectedBit = static_cast<std::uint16_t>(
			allLowFiveBitsSet ^ bit4EqualsBit5);
		return static_cast<std::uint16_t>(
			((response & 0x001FU) << 1U) | protectedBit);
	}

	void Delphi28046304Device::UpdateRotatingDiagnostic(
		const std::uint16_t* response,
		std::size_t wordCount)
	{
		_rotatingDiagnosticPending = false;
		if (response == nullptr || wordCount < 2U)
			return;
		if ((_rotatingDiagnosticCommand & 0x0F00U) == 0x0100U)
		{
			_rotatingDiagnosticValue = EncodeProtectedDiagnosticBits(response[1]);
			_rotatingDiagnosticCommand = 0x0F00U;
		}
		else
		{
			_rotatingDiagnosticCommand = 0x011FU;
		}
	}

	bool Delphi28046304Device::QueueRotatingDiagnostic()
	{
		if (_rotatingDiagnosticPending)
			return false;
		_rotatingDiagnosticPending = true;
		if (!SendCommand(
				_rotatingDiagnosticCommand,
				_rotatingDiagnosticValue,
				[this](const std::uint16_t* response, std::size_t wordCount) {
					UpdateRotatingDiagnostic(response, wordCount);
				}))
		{
			_rotatingDiagnosticPending = false;
			return false;
		}
		return true;
	}

	bool Delphi28046304Device::Transfer(
		const std::uint16_t* transmit,
		std::size_t wordCount,
		Delphi28046304ResponseCallback responseCallback)
	{
		if (transmit == nullptr || wordCount == 0U || wordCount > MaximumWords)
			return false;

		TransferSlot* slot = nullptr;
		for (TransferSlot& candidate : _transferSlots)
		{
			if (candidate.InUse)
				continue;
			candidate.InUse = true;
			slot = &candidate;
			break;
		}
		if (slot == nullptr)
			return false;

		for (std::size_t i = 0U; i < wordCount; ++i)
		{
			slot->Transmit[i * 2U] =
				static_cast<std::uint8_t>(transmit[i] >> 8U);
			slot->Transmit[i * 2U + 1U] =
				static_cast<std::uint8_t>(transmit[i]);
		}

		if (_service.Transfer(
				slot->Transmit,
				slot->Receive,
				wordCount * 2U,
				[slot, wordCount, responseCallback]() mutable {
				if (!responseCallback)
				{
					slot->InUse = false;
					return;
				}
				constexpr std::size_t MaximumResponseWords = 19U;
				std::uint16_t response[MaximumResponseWords] = {};
				for (std::size_t i = 0U; i < wordCount; ++i)
					response[i] = static_cast<std::uint16_t>(
						(static_cast<std::uint16_t>(slot->Receive[i * 2U]) << 8U) |
						slot->Receive[i * 2U + 1U]);
				slot->InUse = false;
				responseCallback(response, wordCount);
			}))
			return true;

		slot->InUse = false;
		return false;
	}

	bool Delphi28046304Device::RequestIdentification(
		Delphi28046304ResponseCallback responseCallback)
	{
		const std::uint16_t request[] = {0x0E1BU, 0x0000U};
		return Transfer(request, 2U, responseCallback);
	}

	bool Delphi28046304Device::SendRevision4Configuration(
		Delphi28046304ResponseCallback responseCallback)
	{
		const std::uint16_t configuration[] = {
			0xCF4CU, 0x25B7U, 0x16ECU, 0x0011U, 0x1E10U,
			0x1E11U, 0x1331U, 0x7575U, 0x0055U, 0x3E00U,
			0x0013U, 0xFB82U, 0x0080U, 0x0080U, 0x0A80U,
			0x0000U, 0x0000U, 0x0000U, 0x00F0U,
		};
		return Transfer(configuration, 19U, responseCallback);
	}

	bool Delphi28046304Device::RequestDiagnostic(
		Delphi28046304ResponseCallback responseCallback)
	{
		const std::uint16_t request[] = {
			0x835FU, 0x0000U, 0x0000U, 0x0000U, 0x0000U,
			0x0000U, 0x0000U, 0x0000U, 0x0000U,
		};
		return Transfer(request, 9U, responseCallback);
	}

	bool Delphi28046304Device::RequestStatus(
		std::uint16_t controlWord,
		Delphi28046304ResponseCallback responseCallback)
	{
		const std::uint16_t discreteOutputWord = static_cast<std::uint16_t>(
			__atomic_load_n(&_discreteOutputs, __ATOMIC_RELAXED));
		const std::uint16_t request[] = {
			0x0B01U, 0x0000U, discreteOutputWord, controlWord,
		};
		return Transfer(request, 4U, responseCallback);
	}

	bool Delphi28046304Device::Read(EmbeddedIOServices::digitalpin_t pin)
	{
		return pin >= 9U && pin <= 11U && ReadDiscreteOutput(static_cast<std::uint8_t>(pin));
	}

	void Delphi28046304Device::Write(EmbeddedIOServices::digitalpin_t pin, bool value)
	{
		if (pin >= 9U && pin <= 11U)
			WriteDiscreteOutput(static_cast<std::uint8_t>(pin), value);
	}

	bool Delphi28046304Device::WriteDiscreteOutput(
		std::uint8_t bit,
		bool value)
	{
		// The E78 uses bits 9-11 of word 2 in the 0B01 transaction.
		if (bit < 9U || bit > 11U)
			return false;

		const std::uint32_t mask = 1UL << bit;
		if (value)
			__atomic_fetch_or(&_discreteOutputs, mask, __ATOMIC_RELAXED);
		else
			__atomic_fetch_and(&_discreteOutputs, ~mask, __ATOMIC_RELAXED);
		return true;
	}

	bool Delphi28046304Device::ReadDiscreteOutput(std::uint8_t bit) const
	{
		if (bit < 9U || bit > 11U)
			return false;
		return (__atomic_load_n(&_discreteOutputs, __ATOMIC_RELAXED) &
			(1UL << bit)) != 0U;
	}

	bool Delphi28046304Device::ConfigureChannelGroups(
		Delphi28046304ResponseCallback responseCallback)
	{
		const std::uint16_t request[] = {0x0F52U, 0x7575U, 0x0055U};
		return Transfer(request, 3U, responseCallback);
	}

	bool Delphi28046304Device::SendCommand(
		std::uint16_t command,
		std::uint16_t value,
		Delphi28046304ResponseCallback responseCallback)
	{
		const std::uint16_t request[] = {command, value};
		return Transfer(request, 2U, responseCallback);
	}

	void Delphi28046304Device::ServiceWatchdog()
	{
		if (_watchdogStartupStage == 0U)
		{
			// This closes the first half of the stock startup sequence. It is
			// staged here because main has already filled DSPI-B's eight-entry
			// software queue through the preceding diagnostic request.
			SendCommand(0x0F14U, 0x3E20U, nullptr);
			_watchdogStartupStage = 1U;
			return;
		}

		if (_watchdogStartupStage == 1U)
		{
			SendCommand(0x0F1AU, 0x0082U, nullptr);
			for (std::size_t repeat = 0U; repeat < 4U; ++repeat)
				SendCommand(0x0F1DU, 0x04F0U, nullptr);
			RequestDiagnostic(nullptr);
			if (QueueRotatingDiagnostic())
				RequestStatus(0x0000U, nullptr);
			_watchdogStartupStage = 2U;
			return;
		}

		if (_watchdogStartupStage == 2U)
		{
			ConfigureChannelGroups(nullptr);
			_watchdogStartupStage = 3U;
			return;
		}

		RequestDiagnostic(nullptr);
		++_diagnosticPass;
		if ((_diagnosticPass & 3U) == 0U && QueueRotatingDiagnostic())
			RequestStatus(0x1FC0U, nullptr);

		++_heartbeatPass;
		if (_heartbeatPass == 30U)
		{
			SendCommand(0x0F14U, 0x3A20U, nullptr);
		}
		else if (_heartbeatPass >= 31U)
		{
			SendCommand(0x0F14U, 0x3E20U, nullptr);
			_heartbeatPass = 0U;
		}
	}
}
