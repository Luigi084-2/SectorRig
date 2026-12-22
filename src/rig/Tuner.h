// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>
namespace rt::rig {
// The pitch (Hz) of the note held in SAMPLES, from a low B on a bass (31 Hz) to 1200 Hz; 0 when there is none that
// is clear. YIN (A. de Cheveigne, H. Kawahara, 2002).
double pitch(const std::vector<float>& samples, double rate);
}
