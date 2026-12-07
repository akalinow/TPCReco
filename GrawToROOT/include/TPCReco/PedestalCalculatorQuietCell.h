#ifndef __PEDESTAL_CALCULATOR_QUIET_CELL_H__
#define __PEDESTAL_CALCULATOR_QUIET_CELL_H__

// Second pass of the pedestal subtraction, run on an event after PedestalCalculatorGRAW.
//
// PedestalCalculatorGRAW takes the pedestal of each channel from a few cells at the start of the frame
// (pedestal.minPedestalCell - maxPedestalCell). That estimate has a statistical error of a few ADC per event,
// and a systematic offset because the baseline is not flat along the frame. This class corrects it: for each
// channel it subtracts the mean of the cells that are away from the signal ("quiet" cells).
//
// Quiet cells: cells above the threshold are marked, the marks are extended by +-maskCells time cells and then
// by +-maskStrips strips of the same direction (strips with the same number in all sections are treated together).
// The remaining cells of a channel are quiet. Channels with fewer than minCells quiet cells are not corrected.
//
// Configuration (pedestal group): quietCells (on/off, handled by the event source), quietThreshold,
// quietMaskStrips, quietMaskCells, quietMinCells.

#include <map>
#include <memory>
#include <tuple>

#include "TPCReco/GeometryTPC.h"
#include "TPCReco/PEventTPC.h"

class PedestalCalculatorQuietCell {

 public:

  // (direction, section, strip number)
  typedef std::tuple<int, int, int> channelKey;

  PedestalCalculatorQuietCell() = default;

  void SetGeometry(std::shared_ptr<GeometryTPC> aGeometryPtr) { myGeometryPtr = aGeometryPtr; }

  void SetThreshold(double value) { threshold = value; }
  void SetMaskStrips(int value) { maskStrips = value; }
  void SetMaskCells(int value) { maskCells = value; }
  void SetMinCells(int value) { minCells = value; }

  double GetThreshold() const { return threshold; }
  int GetMaskStrips() const { return maskStrips; }
  int GetMaskCells() const { return maskCells; }
  int GetMinCells() const { return minCells; }

  // Subtracts the quiet-cell mean of each channel from all its cells. Returns the number of corrected channels.
  int CorrectEvent(PEventTPC &aEvent);

  // Corrections (subtracted values) of the last processed event, for the corrected channels.
  const std::map<channelKey, double> &GetCorrections() const { return corrections; }

 private:

  std::shared_ptr<GeometryTPC> myGeometryPtr;

  double threshold{35};
  int maskStrips{3};
  int maskCells{20};
  int minCells{100};

  std::map<channelKey, double> corrections;
};

#endif
