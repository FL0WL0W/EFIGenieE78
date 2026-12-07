#include "E78AnalogService.h"

using namespace EmbeddedIOServices;

namespace E78
{
    PinRoute<IAnalogService> E78AnalogPinMapper::operator()(analogpin_t pin) const
    {
        switch (pin)
        {
            case 263: return {&mcu, 0};
            case 265: return {&mcu, 1};
            case 109: return {&mcu, 2};
            case 359: return {&mcu, 3};
            case 102: return {&mcu, 4};
            case 110: return {&mcu, 5};
            case 344: return {&mcu, 7};
            case 347: return {&mcu, 17};
            case 345: return {&mcu, 18};
            case 112: return {&mcu, 19};
            case 364: return {&mcu, 22};
            case 357: return {&mcu, 23};
            case 246: return {&mcu, 24};
            case 362: return {&mcu, 26};
            case 146: return {&mcu, 28};
            case 346: return {&mcu, 30};
            case 363: return {&mcu, 31};
            case 145: return {&mcu, 32};
            case 111: return {&mcu, 33};
            case 261: return {&mcu, 34};
            case 262: return {&mcu, 35};
            case 356: return {&mcu, 36};
            case 266: return {&mcu, 39};
            case 267: return {&mcu, 64};
            case 367: return {&mcu, 68};
            case 268: return {&mcu, 72};
            case 365: return {&mcu, 76};
            case 358: return {&mcu, 80};
            case 360: return {&mcu, 82};
            case 361: return {&mcu, 84};
            case 264: return {&mcu, 86};
            case 249: return {&mcu, 88};
            default: return {};
        }
    }
}
