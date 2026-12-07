#ifndef E78ANALOGSERVICE_H
#define E78ANALOGSERVICE_H

#include "AnalogServiceRouter.h"

namespace E78
{
    // Connector pins are encoded as connector * 100 + cavity (X2-63 = 263).
    struct E78AnalogPinMapper
    {
        EmbeddedIOServices::IAnalogService& mcu;

        EmbeddedIOServices::PinRoute<EmbeddedIOServices::IAnalogService> operator()(
            EmbeddedIOServices::analogpin_t pin) const;
    };

    using E78AnalogService = EmbeddedIOServices::AnalogServiceRouter<E78AnalogPinMapper>;
}
#endif
