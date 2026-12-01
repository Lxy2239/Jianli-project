#include "core/IDevice.h"
#include <QThread>
namespace core{


bool IDevice::sleepInterruptible(int milliseconds) const
{
    constexpr int kSliceMs = 10;
    int remaining = milliseconds;
    while (remaining > 0) {
        if (cancelRequested())
            return false;
        const int step = qMin(kSliceMs, remaining);
        QThread::msleep(static_cast<unsigned long>(step));
        remaining -= step;
    }
    return true;
};
}//