#pragma once

#include "mesh.h"

// The model turned to print best: the way Bambu Studio's Orient does it.
// Every broad flat face (and the six axes) is tried as the face that goes
// down on the plate; the pick has the least overhang needing support, a
// large flat base to stick with, and the lowest height. Only the rotation
// changes the mesh: its footprint isn't moved, so place it on the bed after.
Mesh orientForPrinting(const Mesh &mesh);
