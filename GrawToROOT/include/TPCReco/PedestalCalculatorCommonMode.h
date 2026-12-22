#ifndef __PEDESTAL_CALCULATOR_COMMON_MODE_H__
#define __PEDESTAL_CALCULATOR_COMMON_MODE_H__

// Common-mode pedestal: a second pass of the pedestal subtraction, run on an event after PedestalCalculatorGRAW
// (and before PedestalCalculatorQuietCell).
//
// PedestalCalculatorGRAW subtracts from each channel a constant (from the pedestal cells) and, per AGET chip and
// time cell, the average of the 4 FPN channels. The FPN channels do not see the crosstalk inside the chip (a positive
// copy of the chip's signals on all its channels) and carry an inverted copy of the signals of the other AsAd pair,
// which the subtraction writes onto every channel (HIgS 2022 data, WarsawTPC_Claude/code/11_crosstalk.ipynb,
// sections 11-12). This class replaces the FPN average by the common mode of the chip's own quiet strips:
//
// 1. signal channels: any cell above the threshold. Distance of a channel: strip-number distance to the nearest
//    signal channel of the same direction, all sections together.
// 2. per chip and time cell: median over the quiet strips (no signal, distance > minDistance) of the channel
//    value with the FPN average added back (raw minus the constant of the channel). Chips with at least minStrips
//    quiet strips get this common mode.
// 3. chips with fewer quiet strips (covered by the track): median common mode of the other chips of the same
//    AsAd (else of the paired AsAd, 0<->1, 2<->3, same CoBo) plus kappa x (sum of the chip's signal channels).
//    Without such chips the FPN subtraction is kept.
// Every channel of a corrected chip: value + FPN average - common mode.
//
// Configuration (pedestal group): commonMode (on/off, handled by the event source), commonModeThreshold,
// commonModeMinDistance, commonModeMinStrips, commonModeKappa.

#include <functional>
#include <map>
#include <memory>
#include <tuple>

#include "TPCReco/GeometryTPC.h"
#include "TPCReco/PEventTPC.h"

class PedestalCalculatorCommonMode {

 public:

  // (CoBo, AsAd, AGET)
  typedef std::tuple<int, int, int> chipKey;
  // FPN average subtracted by the first pass in a time cell, relative to its mean over the pedestal cells:
  // f(coboId, asadId, agetId, cell)
  typedef std::function<double(int, int, int, int)> fpnFunction;

  enum class Method { commonMode, board, fpn };

  PedestalCalculatorCommonMode() = default;

  void SetGeometry(std::shared_ptr<GeometryTPC> aGeometryPtr) { myGeometryPtr = aGeometryPtr; }

  void SetThreshold(double value) { threshold = value; }
  void SetMinDistance(int value) { minDistance = value; }
  void SetMinStrips(int value) { minStrips = value; }
  void SetKappa(double value) { kappa = value; }

  double GetThreshold() const { return threshold; }
  int GetMinDistance() const { return minDistance; }
  int GetMinStrips() const { return minStrips; }
  double GetKappa() const { return kappa; }

  // Corrects the event. fpn: the FPN average of the first pass (empty: zero, e.g. for events without FPN
  // subtraction or for tests). Returns the number of corrected chips (common mode or board fallback).
  int CorrectEvent(PEventTPC &aEvent, const fpnFunction &fpn = fpnFunction());

  // Method used for each chip with data in the last processed event.
  const std::map<chipKey, Method> &GetMethods() const { return methods; }

 private:

  std::shared_ptr<GeometryTPC> myGeometryPtr;

  double threshold{35};
  int minDistance{10};
  int minStrips{8};
  double kappa{1.35e-3};

  std::map<chipKey, Method> methods;
};

#endif
