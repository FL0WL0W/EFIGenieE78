#ifndef E78SYSTEM_H
#define E78SYSTEM_H

#include "Delphi28046304Device.h"
#include "DelphiDSI.h"
#include "E78DigitalService.h"
#include "E78AnalogService.h"
#include "ICommunicationService.h"
#include "MPC5xxxDigitalService.h"
#include "MPC5xxxETPUService.h"
#include "MPC5xxxETPUDigitalService.h"
#include "MPC5xxxETPUPwmService.h"
#include "MPC5xxxAnalogService.h"
#include "MPC5xxxFlexCAN2Service.h"
#include "MPC5xxxSPIService.h"
#include "MPC5xxxEMIOSTimerService.h"
#include "MPMDevice.h"
#include "MPMSPIService.h"
#include "ON20845-007Device.h"

#include <cstdint>

namespace E78
{
	class E78System final
	{
	private:
		MPC5xxx::MPC5xxxSPIService _on20845SPI;
		MPMSPIService _mpmSPI;
		MPC5xxx::MPC5xxxSPIService _delphi28046304SPI;
		bool _startupComplete = false;
		std::uint32_t _serviceWatchdogCallCount = 0U;
		EmbeddedIOServices::Task _serviceWatchdogTask;

		void ContinueAfterFirstIdentification();
		void ContinueAfterSecondIdentification();
		void ContinueAfterConfiguration();
		void ContinueAfterRevisionPrefix();

	public:
		MPC5xxx::MPC5xxxEMIOSTimerService TimerService;
		MPC5xxx::MPC5xxxEMIOSTimerService E78ServiceTimer;
		MPC5xxx::MPC5xxxDigitalService MPCDigitalService;
		MPC5xxx::MPC5xxxETPUService ETPUService;
		MPC5xxx::MPC5xxxETPUDigitalService ETPUDigitalService{ETPUService};
		MPC5xxx::MPC5xxxETPUPwmService ETPUPwmService{ETPUService};
		E78PwmService PwmService{E78PwmPinMapper{ETPUPwmService}};
		MPC5xxx::DelphiDSI DSI;
		ON20845_007Device ON20845;
		MPMDevice MPM;
		Delphi28046304Device Delphi28046304;
		E78DigitalService DigitalService;
		MPC5xxx::MPC5xxxAnalogService MPCAnalogService;
		E78AnalogService AnalogService;

		E78System();

		bool Initialize();
		void ServiceWatchdogs();
	};
}

#endif
