// Tests of the common-mode pedestal correction on synthetic events.

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "TPCReco/CommonDefinitions.h"
#include "TPCReco/GeometryTPC.h"
#include "TPCReco/PEventTPC.h"
#include "TPCReco/PedestalCalculatorCommonMode.h"

namespace {

const std::string geometryFile = std::string(RESOURCES_DIR) + "geometry_ELITPC_190mbar_3332Vdrift_25MHz.dat";
constexpr int kFirstCell = 5, kLastCell = 506;
using Method = PedestalCalculatorCommonMode::Method;

class PedestalCalculatorCommonModeTest : public ::testing::Test {
 protected:
  void SetUp() override {
    geometry = std::make_shared<GeometryTPC>(geometryFile.c_str(), false);
    event = std::make_unique<PEventTPC>();  // large: on the heap
    event->Clear();
    calculator.SetGeometry(geometry);
  }

  // connected channels of an AGET chip (CoBo 0)
  std::vector<std::shared_ptr<StripTPC>> chip(int asad, int aget) const {
    std::vector<std::shared_ptr<StripTPC>> result;
    for(int ch = 0; ch < geometry->GetAgetNchannels(); ch++) {
      auto s = geometry->GetStripByAget(0, asad, aget, ch);
      if(s) result.push_back(s);
    }
    return result;
  }

  // every cell gets offset, the cells [first, last] get signal on top
  void fill(const std::shared_ptr<StripTPC> &s, double offset, int first = -1, int last = -1, double signal = 0) {
    for(int c = kFirstCell; c <= kLastCell; c++) event->AddValByStrip(s, c, offset + (c >= first && c <= last ? signal : 0));
  }

  double value(const std::shared_ptr<StripTPC> &s, int cell) const {
    auto it = event->GetChargeMap().find(std::make_tuple(s->Dir(), s->Section(), s->Num(), cell));
    return it == event->GetChargeMap().end() ? 0 : it->second;
  }

  PedestalCalculatorCommonMode::chipKey key(int asad, int aget) const { return std::make_tuple(0, asad, aget); }

  std::shared_ptr<GeometryTPC> geometry;
  std::unique_ptr<PEventTPC> event;
  PedestalCalculatorCommonMode calculator;
};

TEST_F(PedestalCalculatorCommonModeTest, RemovesCommonWaveform) {
  // a common pulse on all channels of a chip without signal is removed
  auto strips = chip(0, 0);
  ASSERT_GE(strips.size(), 60u);
  for(auto &s : strips) fill(s, 1.0, 200, 260, 6.0);
  EXPECT_EQ(calculator.CorrectEvent(*event), 1);
  EXPECT_EQ(calculator.GetMethods().at(key(0, 0)), Method::commonMode);
  for(auto &s : strips) {
    EXPECT_NEAR(value(s, 100), 0.0, 1e-9);
    EXPECT_NEAR(value(s, 230), 0.0, 1e-9);
  }
}

TEST_F(PedestalCalculatorCommonModeTest, FpnIsReplaced) {
  // first pass subtracted an FPN shift of 3 ADC in cells 100-150 that is not on the channels:
  // the correction adds it back and subtracts the common mode (0) instead
  auto strips = chip(0, 1);
  ASSERT_GE(strips.size(), 60u);
  auto fpn = [](int, int, int, int cell) { return cell >= 100 && cell <= 150 ? 3.0 : 0.0; };
  fill(strips[0], 0.0, 100, 150, -3.0);
  event->AddValByStrip(strips[0], 300, 500.0);  // signal channel
  for(size_t i = 1; i < strips.size(); i++) fill(strips[i], 0.0, 100, 150, -3.0);
  calculator.SetMinDistance(0);
  calculator.CorrectEvent(*event, fpn);
  EXPECT_EQ(calculator.GetMethods().at(key(0, 1)), Method::commonMode);
  for(auto &s : strips) EXPECT_NEAR(value(s, 120), 0.0, 1e-9);
  EXPECT_NEAR(value(strips[0], 300), 500.0, 1e-9);
}

TEST_F(PedestalCalculatorCommonModeTest, NearStripsAreExcluded) {
  // strips within minDistance of a signal strip carry gas charge: not in the median
  auto strips = chip(0, 2);
  ASSERT_GE(strips.size(), 60u);
  auto signal = strips[strips.size() / 2];
  int nFar = 0;
  for(auto &s : strips) {
    if(s == signal) { fill(s, 0.0, 200, 260, 500.0); continue; }
    const bool near = s->Dir() == signal->Dir() && std::abs(s->Num() - signal->Num()) <= calculator.GetMinDistance();
    fill(s, 0.0, 200, 260, near ? 20.0 : 2.0);
    nFar += !near;
  }
  ASSERT_GE(nFar, calculator.GetMinStrips());
  calculator.CorrectEvent(*event);
  EXPECT_EQ(calculator.GetMethods().at(key(0, 2)), Method::commonMode);
  for(auto &s : strips) {
    if(s == signal) { EXPECT_NEAR(value(s, 230), 498.0, 1e-9); continue; }
    const bool near = s->Dir() == signal->Dir() && std::abs(s->Num() - signal->Num()) <= calculator.GetMinDistance();
    EXPECT_NEAR(value(s, 230), near ? 18.0 : 0.0, 1e-9);
  }
}

TEST_F(PedestalCalculatorCommonModeTest, CoveredChipUsesBoard) {
  // chip (0,0) all signal: common mode of chip (0,1) on the same AsAd + kappa x chip signal
  auto covered = chip(0, 0), other = chip(0, 1);
  calculator.SetMinDistance(0);
  calculator.SetKappa(1e-3);
  for(auto &s : covered) fill(s, 4.0, 200, 210, 100.0);
  for(auto &s : other) fill(s, 4.0);
  EXPECT_EQ(calculator.CorrectEvent(*event), 2);
  EXPECT_EQ(calculator.GetMethods().at(key(0, 0)), Method::board);
  EXPECT_EQ(calculator.GetMethods().at(key(0, 1)), Method::commonMode);
  const double n = covered.size();
  EXPECT_NEAR(value(covered[0], 205), 104.0 - 4.0 - 1e-3 * n * 104.0, 1e-9);
  EXPECT_NEAR(value(covered[0], 100), 4.0 - 4.0 - 1e-3 * n * 4.0, 1e-9);
  EXPECT_NEAR(value(other[0], 205), 0.0, 1e-9);
}

TEST_F(PedestalCalculatorCommonModeTest, PairedAsadFallback) {
  // no other chip with common mode on AsAd 0: the paired AsAd 1 is used
  auto covered = chip(0, 0), other = chip(1, 3);
  calculator.SetMinDistance(0);
  calculator.SetKappa(0);
  for(auto &s : covered) fill(s, 7.0, 200, 210, 100.0);
  for(auto &s : other) fill(s, 7.0);
  calculator.CorrectEvent(*event);
  EXPECT_EQ(calculator.GetMethods().at(key(0, 0)), Method::board);
  EXPECT_NEAR(value(covered[0], 100), 0.0, 1e-9);
}

TEST_F(PedestalCalculatorCommonModeTest, NoBoardKeepsFpn) {
  // only a covered chip, AsAd 2 (pair 3) without data: unchanged
  auto covered = chip(2, 0);
  for(auto &s : covered) fill(s, 4.0, 200, 210, 100.0);
  EXPECT_EQ(calculator.CorrectEvent(*event), 0);
  EXPECT_EQ(calculator.GetMethods().at(key(2, 0)), Method::fpn);
  EXPECT_NEAR(value(covered[0], 205), 104.0, 1e-9);
}

TEST_F(PedestalCalculatorCommonModeTest, MinStrips) {
  // fewer quiet strips than minStrips: no own common mode
  auto strips = chip(0, 3);
  for(size_t i = 0; i < 5; i++) fill(strips[i], 3.0);
  EXPECT_EQ(calculator.CorrectEvent(*event), 0);
  EXPECT_EQ(calculator.GetMethods().at(key(0, 3)), Method::fpn);
  calculator.SetMinStrips(5);
  EXPECT_EQ(calculator.CorrectEvent(*event), 1);
  EXPECT_NEAR(value(strips[0], 100), 0.0, 1e-9);
}

}  // namespace
