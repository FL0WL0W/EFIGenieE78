#ifndef DELPHIDSI_H
#define DELPHIDSI_H

#include "MPC5xxx.h"

#include <cstdint>

namespace MPC5xxx
{
	/**
	 * @brief MPC5xxx two-module DSI chain used by the Delphi ASIC serial input.
	 *
	 * Serializes live eTPU outputs continuously once the ASIC is ready.
	 */
	class DelphiDSI final
	{
	private:
		volatile DSPI_tag* const _leadingModule;
		volatile DSPI_tag* const _clockingModule;
		bool _started = false;

	public:
		DelphiDSI(
			volatile DSPI_tag* leadingModule,
			volatile DSPI_tag* clockingModule,
			std::uint32_t leadingModuleConfiguration,
			std::uint32_t clockingModuleConfiguration,
			std::uint32_t leadingClockTransferAttributes,
			std::uint32_t clockingClockTransferAttributes,
			std::uint32_t serialConfiguration);

		void Start();
	};
}

#endif
