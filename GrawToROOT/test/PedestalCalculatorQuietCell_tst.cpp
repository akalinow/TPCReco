// Tests of the quiet-cell pedestal correction on synthetic events.

#include <memory>
#include <string>

#include "gtest/gtest.h"
#include "TPCReco/CommonDefinitions.h"
#include "TPCReco/GeometryTPC.h"
#include "TPCReco/PEventTPC.h"
#include "TPCReco/PedestalCalculatorQuietCell.h"

namespace {

const std::string geometryFile = std::string(RESOURCES_DIR) + "geometry_ELITPC_190mbar_3332Vdrift_25MHz.dat";
constexpr int kFirstCell = 5, kLastCell = 506;
constexpr int kDirU = definitions::projection_type::DIR_U;

class PedestalCalculatorQuietCellTest : public ::testing::Test {
 protected:
  void SetUp() override {
    geometry = std::make_shared<GeometryTPC>(geometryFile.c_str(), false);
    event = std::make_unique<PEventTPC>();  // large: on the heap
    event->Clear();
    calculator.SetGeometry(geometry);
    for(int sec = 0; sec < 3 && section < 0; sec++)
      if(geometry->GetStripByDir(kDirU, sec, 45) && geometry->GetStripByDir(kDirU, sec, 65)) section = sec;
    ASSERT_GE(section, 0) << "no section with U strips 45-65";
  }

  std::shared_ptr<StripTPC> strip(int num) const { return geometry->GetStripByDir(kDirU, section, num); }

  // every cell of the strip gets the offset, the cells [first, last] get the signal on top
  void fillStrip(int num, double offset, int first = -1, int last = -1, double signal = 0) {
    auto s = strip(num);
    ASSERT_TRUE(s) << "no U strip " << num << " in section " << section;
    for(int c = kFirstCell; c <= kLastCell; c++) event->AddValByStrip(s, c, offset + (c >= first && c <= last ? signal : 0));
  }

  double value(int num, int cell) const {
    auto it = event->GetChargeMap().find(std::make_tuple(kDirU, section, num, cell));
    return it == event->GetChargeMap().end() ? 0 : it->second;
  }

  std::shared_ptr<GeometryTPC> geometry;
  std::unique_ptr<PEventTPC> event;
  PedestalCalculatorQuietCell calculator;
  int section{-1};
};

TEST_F(PedestalCalculatorQuietCellTest, RemovesFlatOffset) {
  fillStrip(50, 3.0);
  EXPECT_EQ(calculator.CorrectEvent(*event), 1);
  EXPECT_NEAR(calculator.GetCorrections().at(std::make_tuple(kDirU, section, 50)), 3.0, 1e-9);
  EXPECT_NEAR(value(50, 100), 0.0, 1e-9);
  EXPECT_NEAR(value(50, kLastCell), 0.0, 1e-9);
}

TEST_F(PedestalCalculatorQuietCellTest, SignalIsMasked) {
  // signal on strip 50 in cells 200-260; neighbour strips (within +-maskStrips) carry only the offset
  fillStrip(50, 3.0, 200, 260, 500.0);
  fillStrip(52, -2.0);
  fillStrip(60, 1.0);
  EXPECT_EQ(calculator.CorrectEvent(*event), 3);
  // the mean of the quiet cells excludes the signal and +-maskCells around it
  EXPECT_NEAR(value(50, 100), 0.0, 1e-9);
  EXPECT_NEAR(value(50, 230), 500.0, 1e-9);
  EXPECT_NEAR(value(52, 230), 0.0, 1e-9);
  EXPECT_NEAR(value(60, 230), 0.0, 1e-9);
}

TEST_F(PedestalCalculatorQuietCellTest, NeighbourMaskUsesSignalCells) {
  // strip 52 has a small excess under the signal of strip 50 (cross talk / diffusion): masked, so not in its mean
  fillStrip(50, 0.0, 200, 260, 500.0);
  fillStrip(52, 2.0, 200, 260, 10.0);
  calculator.CorrectEvent(*event);
  EXPECT_NEAR(calculator.GetCorrections().at(std::make_tuple(kDirU, section, 52)), 2.0, 1e-9);
  // the same excess on a strip outside the mask enters the mean
  event->Clear();
  fillStrip(50, 0.0, 200, 260, 500.0);
  fillStrip(60, 2.0, 200, 260, 10.0);
  calculator.CorrectEvent(*event);
  EXPECT_NEAR(calculator.GetCorrections().at(std::make_tuple(kDirU, section, 60)), 2.0 + 10.0 * 61 / 502, 1e-9);
}

TEST_F(PedestalCalculatorQuietCellTest, TooFewQuietCellsKeepsChannel) {
  // signal over most of the frame: fewer than minCells quiet cells
  fillStrip(50, 3.0, 50, 480, 100.0);
  EXPECT_EQ(calculator.CorrectEvent(*event), 0);
  EXPECT_NEAR(value(50, 10), 3.0, 1e-9);
  calculator.SetMinCells(10);
  EXPECT_EQ(calculator.CorrectEvent(*event), 1);
  EXPECT_NEAR(value(50, 10), 0.0, 1e-9);
}

TEST_F(PedestalCalculatorQuietCellTest, ThresholdAndMaskSettings) {
  // a 30 ADC bump stays below the default threshold (35) and enters the mean
  fillStrip(50, 0.0, 200, 201, 30.0);
  calculator.CorrectEvent(*event);
  EXPECT_NEAR(calculator.GetCorrections().at(std::make_tuple(kDirU, section, 50)), 60.0 / 502, 1e-9);
  // with a lower threshold it is masked, with +-0 cells only the bump itself
  event->Clear();
  fillStrip(50, 0.0, 200, 201, 30.0);
  calculator.SetThreshold(20);
  calculator.SetMaskCells(0);
  calculator.CorrectEvent(*event);
  EXPECT_NEAR(calculator.GetCorrections().at(std::make_tuple(kDirU, section, 50)), 0.0, 1e-9);
}

TEST_F(PedestalCalculatorQuietCellTest, NoGeometryNoCorrection) {
  PedestalCalculatorQuietCell noGeometry;
  fillStrip(50, 3.0);
  EXPECT_EQ(noGeometry.CorrectEvent(*event), 0);
  EXPECT_NEAR(value(50, 100), 3.0, 1e-9);
}

}  // namespace
