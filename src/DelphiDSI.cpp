#include "DelphiDSI.h"

namespace
{
	constexpr std::uint32_t kHalt = 0x00000001U;
	constexpr std::uint32_t kPCS0 = 0x00010000U;
}

namespace MPC5xxx
{
	DelphiDSI::DelphiDSI(
		volatile DSPI_tag* leadingModule,
		volatile DSPI_tag* clockingModule,
		std::uint32_t leadingModuleConfiguration,
		std::uint32_t clockingModuleConfiguration,
		std::uint32_t leadingClockTransferAttributes,
		std::uint32_t clockingClockTransferAttributes,
		std::uint32_t serialConfiguration)
		: _leadingModule(leadingModule),
		  _clockingModule(clockingModule)
	{
		// E78 routing: DSPI-C supplies SCK/PCS0, and the chained 21-bit
		// stream exits through SOUTA after DSPI-A's five leading bits.
		SIU.DISR.R = 0xA8000100U;

		_leadingModule->MCR.R = leadingModuleConfiguration | kHalt;
		_clockingModule->MCR.R = clockingModuleConfiguration | kHalt;
		_leadingModule->TCR.R = 0U;
		_clockingModule->TCR.R = 0U;
		_leadingModule->RSER.R = 0U;
		_clockingModule->RSER.R = 0U;
		_leadingModule->CTAR[1].R = leadingClockTransferAttributes;
		_clockingModule->CTAR[0].R = clockingClockTransferAttributes;
		_leadingModule->DSICR.R = serialConfiguration;
		_clockingModule->DSICR.R = serialConfiguration;
		_leadingModule->PUSHR.R = kPCS0;
		_clockingModule->PUSHR.R = kPCS0;
	}

	void DelphiDSI::Start()
	{
		if (_started)
			return;
		// Match stock order: release the DSPI-A chained slave first, followed
		// by the DSPI-C clocking master that initiates the continuous stream.
		_leadingModule->MCR.R &= ~kHalt;
		_clockingModule->MCR.R &= ~kHalt;
		_started = true;
	}
}
