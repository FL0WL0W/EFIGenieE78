#include "E78DigitalService.h"

using namespace EmbeddedIOServices;

namespace E78
{
    PinRoute<IDigitalService> E78DigitalPinMapper::Input(digitalpin_t pin) const
    {
        switch (pin)
        {
        case 103U: return {&mcu, 155U}; // X1-3  Mass air-flow signal
        case 104U: return {&mcu, 115U}; // X1-4
        case 105U: return {&mcu, 117U}; // X1-5
        case 106U: return {&mcu, 92U};  // X1-6
        case 107U: return {&mcu, 175U}; // X1-7
        case 108U: return {&mcu, 163U}; // X1-8  Humidity sensor signal
        case 118U: return {&mcu, 118U}; // X1-18 Accessory wakeup serial data
        case 133U: return {&mcu, 203U}; // X1-33 Brake signal
        case 134U: return {&mcu, 204U}; // X1-34 Park/neutral signal
        case 144U: return {&mcu, 178U}; // X1-44
        case 147U: return {&mcu, 190U}; // X1-47 Charge-indicator feedback

        case 231U: return {&mcu, 116U}; // X2-31 Oil-pressure switch
        case 245U: return {&mcu, 177U}; // X2-45 SENT1 signal
        case 256U: return {&mcu, 147U}; // X2-56 Crankshaft signal (eTPU B0)
        case 257U: return {&mcu, 149U}; // X2-57 Exhaust camshaft signal
        case 259U: return {&mcu, 151U}; // X2-59
        case 260U: return {&mcu, 148U}; // X2-60 Intake camshaft signal
        case 269U: return {&mcu, 181U}; // X2-69 Knock sensor signal
        case 301U: return {&mcu, 121U}; // X3-1  Reverse switch
        case 302U: return {&mcu, 123U}; // X3-2
        case 318U: return {&mcu, 130U}; // X3-18
        case 333U: return {&mcu, 154U}; // X3-33
        case 334U: return {&mcu, 157U}; // X3-34
        case 348U: return {&mcu, 165U}; // X3-48 Vehicle-speed signal
        case 353U: return {&mcu, 152U}; // X3-53
        case 354U: return {&mcu, 153U}; // X3-54
        case 355U: return {&mcu, 164U}; // X3-55 Vehicle-speed signal
        default: return {};
        }
    }

    uint16_t ETPUChannel(uint16_t pin)
    {
        switch (pin)
        {
        case 127U: return 29; // X1-27 Starter-enable relay
        case 150U: return 51; // X1-50
        case 201U: return 52; // X2-1  Ignition control
        case 202U: return 18; // X2-2  Injector control
        case 203U: return 19; // X2-3  Injector control
        case 204U: return 20; // X2-4  Injector control
        case 205U: return 21; // X2-5  Injector control
        case 206U: return 22; // X2-6  Injector control
        case 207U: return 23; // X2-7  Injector control
        case 208U: return 24; // X2-8  Injector control
        case 209U: return 25; // X2-9  Injector control
        case 210U: return DSIChannel(12); // X2-10 Cam phaser exhaust
        case 211U: return DSIChannel(13); // X2-11 Cam phaser intake
        case 212U: return DSIChannel(14); // X2-12
        case 214U: return DSIChannel(6);  // X2-14 Thermostat heater
        case 217U: return 53; // X2-17 Ignition control
        case 218U: return 58; // X2-18 Ignition control
        case 232U: return DSIChannel(15); // X2-32
        case 233U: return 54; // X2-33 Ignition control
        case 234U: return 57; // X2-34 Ignition control
        case 252U: return DSIChannel(1); // X2-52 O2 heater
        case 253U: return 55; // X2-53 Ignition control
        case 254U: return 56; // X2-54 Ignition control
        case 255U: return 59; // X2-55 Ignition control
        case 272U: return DSIChannel(0); // X2-72 O2 heater
        case 303U: return DSIChannel(19); // X3-3
        case 304U: return DSIChannel(17); // X3-4
        case 305U: return DSIChannel(18); // X3-5
        case 306U: return DSIChannel(16); // X3-6
        case 308U: return DSIChannel(10); // X3-8
        case 309U: return DSIChannel(11); // X3-9
        case 310U: return DSIChannel(8);  // X3-10 EVAP purge output
        case 311U: return DSIChannel(4);  // X3-11
        case 312U: return DSIChannel(9);  // X3-12 Intake manifold valve
        case 313U: return DSIChannel(7);  // X3-13 Turbo bypass output
        case 314U: return DSIChannel(20); // X3-14
        case 315U: return DSIChannel(5);  // X3-15 Wastegate output
        case 316U: return DSIChannel(3);  // X3-16 tentative O2 heater output
        case 317U: return 41; // X3-17 Generator field duty cycle
        case 332U: return DSIChannel(2); // X3-32 O2 heater output
        default: return 0xffff;
        }
    }

    PinRoute<IDigitalService> E78DigitalPinMapper::Output(digitalpin_t pin) const
    {
        const auto channel = ETPUChannel(pin);
        if (channel != 0xffff) return {&etpu, channel};
        switch (pin)
        {
        case 114U: return {&mcu, 191U}; // X1-14 Secondary fuel-pump relay
        case 128U: return {&mcu, 197U}; // X1-28 Primary fuel-pump relay
        case 140U: return {&mcu, 180U}; // X1-40 Powertrain relay
        case 141U: return {&mcu, 185U}; // X1-41 Cooling-fan relay
        case 147U: return {&mcu, 196U}; // X1-47 Charge-indicator control
        case 151U: return {&delphi, 10U}; // X1-51 Delphi output 10
        case 152U: return {&mcu, 159U}; // X1-52 Check-engine indicator
        case 153U: return {&mcu, 114U}; // X1-53 A/C compressor clutch relay
        case 154U: return {&delphi, 9U};  // X1-54 High-speed fan relay
        case 155U: return {&mcu, 199U}; // X1-55
        case 156U: return {&delphi, 11U}; // X1-56 EVAP canister vent

        case 215U: return {&mcu, 187U}; // X2-15 ETC open
        case 216U: return {&mcu, 188U}; // X2-16 ETC close

        case 307U: return {&mcu, 101U}; // X3-7
        default: return {};
        }
    }

    PinRoute<IDigitalService> E78DigitalPinMapper::operator()(digitalpin_t pin, PinAccess access) const
    {
        if (access == PinAccess::Output) return Output(pin);
        const auto input = Input(pin);
        if (access == PinAccess::Read && input.service == nullptr) return Output(pin);
        return input;
    }
}
