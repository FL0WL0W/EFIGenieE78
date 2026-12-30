#ifndef E78DIGITALSERVICE_H
#define E78DIGITALSERVICE_H

#include "DigitalServiceRouter.h"
#include "PwmServiceRouter.h"

namespace E78
{
    // Linear eTPU channels (A0..31, B0..31). Only the five low bits of
    // DSPI-A precede the 16 DSPI-C bits in the 21-bit chain (RM 2-4, 2-7).
    constexpr uint16_t DSIChannel(unsigned bit)
    {
        return bit < 16 ? (bit + 12) % 16 : 32 + (31 - bit);
    }

    uint16_t ETPUChannel(uint16_t pin);

    struct E78PwmPinMapper
    {
        EmbeddedIOServices::IPwmService &etpu;
        EmbeddedIOServices::PinRoute<EmbeddedIOServices::IPwmService> operator()(
            uint16_t pin, EmbeddedIOServices::PinAccess access) const
        {
            const auto channel = ETPUChannel(pin);
            if (channel == 0xffff || access == EmbeddedIOServices::PinAccess::Input) return {};
            return {&etpu, channel};
        }
    };

    using E78PwmService = EmbeddedIOServices::PwmServiceRouter<E78PwmPinMapper>;

    // Connector pins are encoded as connector * 100 + cavity (X1-53 = 153).
    // Input and read routes prefer feedback; output routes select control pins.
    struct E78DigitalPinMapper
    {
        EmbeddedIOServices::IDigitalService& mcu;
        EmbeddedIOServices::IDigitalService& etpu;
        EmbeddedIOServices::IDigitalService& delphi;

        EmbeddedIOServices::PinRoute<EmbeddedIOServices::IDigitalService> operator()(
            EmbeddedIOServices::digitalpin_t pin, EmbeddedIOServices::PinAccess access) const;

    private:
        EmbeddedIOServices::PinRoute<EmbeddedIOServices::IDigitalService> Input(
            EmbeddedIOServices::digitalpin_t pin) const;
        EmbeddedIOServices::PinRoute<EmbeddedIOServices::IDigitalService> Output(
            EmbeddedIOServices::digitalpin_t pin) const;
    };

    using E78DigitalService = EmbeddedIOServices::DigitalServiceRouter<E78DigitalPinMapper>;
}
#endif
