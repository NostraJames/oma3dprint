#pragma once

class Backend;
class Monitor;

// The slicer and the monitor share one printer: whichever view it's set in,
// both use it. On first run the monitor takes the printer the slicer found,
// which may be Print HUD's or Plate's.
void linkPrinters(Backend &plate, Monitor &monitor);
