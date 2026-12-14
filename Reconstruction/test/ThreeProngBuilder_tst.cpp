// Tests of ThreeProngBuilder on synthetic events: straight prongs from a common vertex, deposited
// with Gaussian smearing on a (time, strip) grid in the U/V/W projections.
#include <cmath>
#include <map>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include "TPCReco/GeometryTPC.h"
#include "TPCReco/ThreeProngBuilder.h"

namespace {

std::shared_ptr<GeometryTPC> geometry() {
  static auto aGeometry =
      std::make_shared<GeometryTPC>(RESOURCES_DIR "geometry_ELITPC_190mbar_3332Vdrift_25MHz.dat", false);
  return aGeometry;
}

struct Prong { TVector3 end; double braggFraction; };

// hits of prongs from the vertex: charge per mm rising towards the end (a crude Bragg curve),
// smeared with sigma [mm] and binned in cells of timeBin x stripBin [mm]
std::vector<Hit2DCollection> makeHits(const TVector3 &vertex, const std::vector<Prong> &prongs,
                                      double sigma = 1.0, double timeBin = 0.5, double stripBin = 1.5) {
  std::vector<Hit2DCollection> hits(3);
  for (int iDir = 0; iDir < 3; ++iDir) {
    const TVector3 pitch = geometry()->GetStripPitchVector3D(iDir);
    std::map<std::pair<int, int>, double> cells;
    for (const auto &aProng : prongs) {
      const TVector3 delta = aProng.end - vertex;
      const double length = delta.Mag();
      const double step = 0.2;
      for (double lambda = 0; lambda <= length; lambda += step) {
        const double f = lambda / length;
        const double dEdx = 1.0 + aProng.braggFraction * std::exp(-std::pow((1 - f) * length / 3.0, 2));
        const TVector3 p = vertex + f * delta;
        const double time = p.Z(), strip = p * pitch;
        const int it0 = std::floor((time - 4 * sigma) / timeBin), it1 = std::floor((time + 4 * sigma) / timeBin);
        const int is0 = std::floor((strip - 4 * sigma) / stripBin), is1 = std::floor((strip + 4 * sigma) / stripBin);
        for (int it = it0; it <= it1; ++it) {
          for (int is = is0; is <= is1; ++is) {
            const double dt = (it + 0.5) * timeBin - time, ds = (is + 0.5) * stripBin - strip;
            cells[{it, is}] += 100 * step * dEdx * std::exp(-(dt * dt + ds * ds) / (2 * sigma * sigma));
          }
        }
      }
    }
    double maxCharge = 0;
    for (const auto &cell : cells) maxCharge = std::max(maxCharge, cell.second);
    for (const auto &[index, charge] : cells) {
      if (charge < 0.02 * maxCharge) continue;  // threshold, as the hit filter
      hits[iDir].push_back(Hit2D((index.first + 0.5) * timeBin, (index.second + 0.5) * stripBin, charge));
    }
  }
  return hits;
}

// two-prong track as from the standard fit: two collinear segments from the vertex
Track3D makeTwoProng(const TVector3 &vertex, const TVector3 &alphaEnd, double carbonLength,
                     const std::vector<Hit2DCollection> &hits) {
  const TVector3 tangent = (alphaEnd - vertex).Unit();
  Track3D aTrack;
  for (const TVector3 &end : {alphaEnd, vertex - carbonLength * tangent}) {
    TrackSegment3D aSegment;
    aSegment.setGeometry(geometry());
    aSegment.setStartEnd(vertex, end);
    aSegment.setRecHits(hits);
    aTrack.addSegment(aSegment);
  }
  return aTrack;
}

// distance of the nearest segment end to the point
double nearestEnd(const Track3D &aTrack, const TVector3 &aPoint) {
  double best = 1E9;
  for (const auto &aSegment : aTrack.getSegments()) best = std::min(best, (aSegment.getEnd() - aPoint).Mag());
  return best;
}

}  // namespace

TEST(ThreeProngBuilderTest, StraightTrackHasConstantWidth) {
  const TVector3 vertex(10, -5, 0), end(70, 15, 10);
  const auto hits = makeHits(vertex, {{end, 0.0}});
  TrackSegment3D aSegment;
  aSegment.setGeometry(geometry());
  aSegment.setStartEnd(vertex, end);
  aSegment.setRecHits(hits);
  ThreeProngBuilder aBuilder;
  int nUsed = 0;
  for (int iDir = 0; iDir < 3; ++iDir) {
    const auto aProfile = aBuilder.getWidthProfile(aSegment, iDir);
    if (aProfile.width.empty()) continue;
    ++nUsed;
    const double baseline = aProfile.median(aSegment.getLength());
    EXPECT_GT(baseline, 0.3);
    EXPECT_LT(baseline, 2.0);
    EXPECT_EQ(aBuilder.findGrowthBin(aProfile, baseline), -1) << "projection " << iDir;
  }
  EXPECT_GE(nUsed, 2);
}

TEST(ThreeProngBuilderTest, TwoProngIsKept) {
  const TVector3 vertex(0, 0, 0), alphaEnd(60, 20, 8);
  const TVector3 carbonEnd = vertex - 8.0 * (alphaEnd - vertex).Unit();
  const auto hits = makeHits(vertex, {{alphaEnd, 2.0}, {carbonEnd, 0.5}});
  const Track3D aTrack = makeTwoProng(vertex, alphaEnd, 8.0, hits);
  const auto aResult = ThreeProngBuilder().build(aTrack);
  EXPECT_FALSE(aResult.valid) << aResult.message;
}

TEST(ThreeProngBuilderTest, BranchingSegmentIsSplit) {
  // as the event of the request: one long prong, on the other side of the vertex a prong nearly
  // collinear with it and one at an angle; the standard fit gives one line split at the vertex
  const TVector3 vertex(5, -10, -30);
  const TVector3 endA = vertex + 55 * TVector3(1, 0.3, 0.25).Unit();
  const TVector3 endB = vertex + 25 * TVector3(-1, -0.25, -0.3).Unit();
  const TVector3 endC = vertex + 20 * TVector3(-1, 0.6, -0.6).Unit();
  const auto hits = makeHits(vertex, {{endA, 2.0}, {endB, 2.0}, {endC, 2.0}});
  const Track3D aTwoProng = makeTwoProng(vertex, endA, 15.0, hits);

  const auto aResult = ThreeProngBuilder().build(aTwoProng);
  ASSERT_TRUE(aResult.valid) << aResult.message;
  EXPECT_EQ(aResult.splitSegment, 1);
  EXPECT_LT(aResult.loss3Prong, aResult.loss2Prong);
  const auto &segments = aResult.track.getSegments();
  ASSERT_EQ(segments.size(), 3u);
  for (const auto &aSegment : segments) {
    EXPECT_EQ(aSegment.getPID(), pid_type::ALPHA);
    EXPECT_LT((aSegment.getStart() - vertex).Mag(), 2.0);
  }
  EXPECT_GE(segments[0].getLength(), segments[1].getLength());
  EXPECT_GE(segments[1].getLength(), segments[2].getLength());
  for (const TVector3 &end : {endA, endB, endC}) EXPECT_LT(nearestEnd(aResult.track, end), 2.0);
}

TEST(ThreeProngBuilderTest, VariousOrientations) {
  // long prong A; prongs B, C at +-halfAngle about the direction opposite to A (rotated about
  // an axis perpendicular to it); the branching side is the short (carbon) or the long segment
  struct Case { TVector3 direction; double halfAngle; bool branchOnLongSide; };
  const std::vector<Case> cases = {{TVector3(1, 0.2, 0.1), 0.35, false},  {TVector3(0.3, 1, -0.2), 0.3, false},
                                   {TVector3(1, -0.5, 0.6), 0.5, false},  {TVector3(-0.6, 0.4, 0.3), 0.4, false},
                                   {TVector3(1, 0.4, -0.3), 0.35, true}};
  for (const auto &aCase : cases) {
    const TVector3 vertex(-5, 8, 20);
    const TVector3 t = aCase.direction.Unit(), axis = t.Orthogonal().Unit();
    TVector3 tB = -t, tC = -t;
    tB.Rotate(aCase.halfAngle, axis);
    tC.Rotate(-aCase.halfAngle, axis);
    const double lengthA = aCase.branchOnLongSide ? 15 : 50, lengthB = aCase.branchOnLongSide ? 45 : 25, lengthC = 22;
    const TVector3 endA = vertex + lengthA * t, endB = vertex + lengthB * tB, endC = vertex + lengthC * tC;
    const auto hits = makeHits(vertex, {{endA, 2.0}, {endB, 2.0}, {endC, 2.0}});
    // the standard fit: line along A, the other segment along the mean of B and C
    const Track3D aTwoProng = makeTwoProng(vertex, endA, 0.5 * (lengthB + lengthC), hits);
    const auto aResult = ThreeProngBuilder().build(aTwoProng);
    SCOPED_TRACE(::testing::Message() << "direction (" << t.X() << ", " << t.Y() << ", " << t.Z()
                                      << "), half angle " << aCase.halfAngle << ": " << aResult.message);
    ASSERT_TRUE(aResult.valid);
    EXPECT_EQ(aResult.splitSegment, 1);
    ASSERT_EQ(aResult.track.getSegments().size(), 3u);
    EXPECT_LT((aResult.track.getSegments().front().getStart() - vertex).Mag(), 2.0);
    for (const TVector3 &end : {endA, endB, endC}) EXPECT_LT(nearestEnd(aResult.track, end), 2.5);
  }
}
