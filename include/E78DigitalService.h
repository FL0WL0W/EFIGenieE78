#ifndef E78DIGITALSERVICE_H
#define E78DIGITALSERVICE_H

#include "DigitalServiceRouter.h"

namespace E78
{
    // Connector pins are encoded as connector * 100 + cavity (X1-53 = 153).
    // Input and read routes prefer feedback; output routes select control pins.
    struct E78DigitalPinMapper
    {
        EmbeddedIOServices::IDigitalService& mcu;
        EmbeddedIOServices::IDigitalService& dsi;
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
