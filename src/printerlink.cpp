#include "printerlink.h"

#include <QObject>

#include "backend.h"
#include "monitor.h"

void linkPrinters(Backend &plate, Monitor &monitor) {
    auto same = [&] {
        return plate.host() == monitor.host() && plate.serial() == monitor.serial()
               && plate.accessCode() == monitor.accessCode();
    };
    if (monitor.host().isEmpty() && plate.printerReady())
        monitor.connectPrinter(plate.host(), plate.serial(), plate.accessCode());
    else if (!monitor.host().isEmpty() && !same())
        plate.setPrinter(monitor.host(), monitor.serial(), monitor.accessCode());

    // The plate matches a model's colours to what's in the AMS.
    plate.setSpools(monitor.spools());
    QObject::connect(&monitor, &Monitor::spoolsChanged, &plate, [&plate, &monitor] { plate.setSpools(monitor.spools()); });

    QObject::connect(&plate, &Backend::printerChanged, &monitor, [&plate, &monitor, same] {
        if (!same())
            monitor.connectPrinter(plate.host(), plate.serial(), plate.accessCode());
    });
    QObject::connect(&monitor, &Monitor::settingsChanged, &plate, [&plate, &monitor, same] {
        if (!same())
            plate.setPrinter(monitor.host(), monitor.serial(), monitor.accessCode());
    });
}
