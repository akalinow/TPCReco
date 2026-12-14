#ifndef TPCRECO_RECONSTRUCTION_THREE_PRONG_BUILDER_H_
#define TPCRECO_RECONSTRUCTION_THREE_PRONG_BUILDER_H_

#include <array>
#include <memory>
#include <string>
#include <vector>

#include <TVector3.h>

#include "TPCReco/Hit2D.h"
#include "TPCReco/TrackSegment3D.h"
#include "TPCReco/Track3D.h"

class IonRangeCalculator;
class GeometryTPC;

class GeometryTPC;

/// Three-prong reconstruction (e.g. 12C -> 3 alpha) on top of the standard two-prong fit.
///
/// Input: the two-prong track of the standard reconstruction (two collinear segments starting at
/// the common vertex, with their rec hits and geometry). Steps:
///  1. Width profile: for each segment and U/V/W projection, the charge-weighted RMS of the hit
///     distances from the 2D projection of the segment, in bins along the segment from the vertex
///     (up to widthRangeExtension x the length beyond its end). The baseline is the smallest median
///     width of the segments (the width of a single track).
///  2. Split: a segment is split where its width grows above
///     max(growthFactor x baseline, baseline + minGrowth) for minGrowthBins consecutive bins, or
///     where the charge profile across the track (smoothed over the hit cell size) has two peaks
///     with a dip between them for minDipBins consecutive bins (two tracks, also short ones whose
///     width cannot grow for long); the earliest position over the projections and both criteria.
///  3. Branches in each projection: the hits not explained by the other segment (farther than
///     otherRadius from it), beyond max(minBranchRadius, splitRadiusFraction x split distance)
///     from the 2D vertex, are histogrammed in the angle about the 2D vertex (all directions except
///     the other segment); the two highest peaks give the branch directions, refined by a two-line
///     fit through the 2D vertex (each hit counts for the nearer line). If there is only one peak
///     the branches overlap in that projection ("ambiguous"). The branch ends: half maximum of the
///     falling edge after the outermost peak of the charge along each branch; the charge profile
///     is cut where the hits get much wider (faint unrelated charge) and at maxBranchLengthFactor
///     x the longest two-prong segment.
///     Without growth or dip, a segment is also split at the vertex if two branches are seen about
///     the vertex in a projection (short branches at a large angle to the segment).
///  4. 3D end points: a linear least-squares fit of each end point to 2D end points (time and
///     strip coordinate; in an ambiguous projection the line of the branches), any subset of them
///     (one 2D end can be false, e.g. along a noisy strip, while the other end of that projection
///     is right), at least 4 equations (so that the times are checked), RMS residual up to
///     maxEndResidual. Of the pairs of such end points that do not share a 2D end, the one whose
///     three prongs give the smallest nearest-segment loss over the hits of all projections is
///     kept (this also assigns branches that end at the same time). Only pairs whose three prongs
///     (with the other segment) are separated in the raw images (below) and not longer than
///     maxBranchLengthFactor x the longest two-prong segment are considered: a branch along the
///     other segment has a low loss only because it shares its hits.
///  5. Refinement: common vertex and the three directions fitted (Minuit2, lengths fixed) with
///     the nearest-segment loss, then the lengths: in each projection the half maximum of the
///     falling edge after the Bragg peak along the prong, the median over the projections. The
///     direction fit adds (|sum p - balance| / momentumSigma)^2 to the loss (alpha momenta from the
///     lengths, range in the gas; balance: setMomentumBalance, default 0).
///  6. The three-prong track is kept if |sum p - balance| < maxMomentumImbalance, if every two
///     prongs are at least minProngAngle apart in 3D
///     (the end candidates of step 4 must also be separated by minProngSeparation track widths in a
///     raw image; that alone does not tell short 8Be alphas from a fuzzy carbon: both 3-4 widths),
///     its nearest-segment loss
///     is below maxLossRatio x the loss of the two-prong track refitted with the same freedom
///     (common vertex, independent directions, lengths from the charge: a kink or a misfit is not
///     a third prong), and, for a split made only from the branch angles about the vertex (no
///     width growth or dip), that two-prong loss is below maxTwoProngLoss (above it the two-prong
///     fit failed). The losses are over the hits within maxDistance of either track (hits far from
///     both, e.g. a noisy strip, would add the same amount to both). Cuts set on the first 20
///     events of the HIgS 2026 8.26 MeV list, classified by eye. The three segments are alphas,
///     the longest first.
class ThreeProngBuilder {

public:

  struct Settings {
    // width profile and split
    double widthBin{2.0};             ///< [mm] bin along the segment (3D length)
    double widthRadius{15.0};         ///< [mm] hits up to this distance from the 2D projection
    double widthRangeExtension{0.5};  ///< profile up to (1 + this) x segment length from the vertex
    double minBinChargeFraction{0.05};///< bins with less charge (fraction of the largest bin) are not used
    double minProjLength{5.0};        ///< [mm] shorter 2D projections of a segment are not used ...
    double minProjFraction{0.3};      ///< ... nor those shorter than this fraction of the 3D length
    double growthFactor{1.5};         ///< growth: width > growthFactor x baseline ...
    double minGrowth{0.5};            ///< [mm] ... and > baseline + minGrowth ... (1 mm missed a 3-prong at 110 mbar)
    int minGrowthBins{3};             ///< ... in this many consecutive bins
    double transverseBin{0.5};        ///< [mm] bin of the charge profile across the track (dip search)
    double dipPeakFraction{0.25};     ///< dip: both peaks above this fraction of the profile maximum ...
    double minDipSeparation{2.5};     ///< [mm] ... at least this far apart (and 1.5 x the hit cell size across the track) ...
    double dipFraction{0.8};          ///< ... the minimum between them below this fraction of the lower peak ...
    int minDipBins{2};                ///< ... in this many consecutive bins along the segment
    // branches in the 2D projections
    double minBranchRadius{3.0};      ///< [mm] hits closer to the 2D vertex do not give the branch angle
    double otherRadius{3.0};          ///< [mm] hits closer to the other segment are not used for the branches
    double otherAngle{0.35};          ///< [rad] angles within this of the other segment are not used for the branches
    double splitRadiusFraction{0.5};  ///< ... nor those closer than this fraction of the split distance
    double angleBin{0.02};            ///< [rad] bin of the hit angle histogram
    double minBranchAngle{0.1};       ///< [rad] smallest angle between the two branch peaks in 2D
    double minSecondPeakFraction{0.15};///< second peak below this fraction of the first: one direction
    double branchRadius{4.0};         ///< [mm] hits up to this distance from a 2D branch for its end
    double profileBin{1.0};           ///< [mm] bin of the charge profile along a 2D branch
    double maxGap{3.0};               ///< [mm] gap (charge below threshold) allowed inside a branch
    double endThreshold{0.1};         ///< branch end: charge below this fraction of its maximum
    double widthJumpFactor{1.5};      ///< branch end: at most where the RMS hit distance from the branch exceeds this
                                      ///< factor x its median before the charge maximum (2 bins; faint wide charge)
    double maxBranchLengthFactor{1.2};///< a branch is at most this factor x the longest two-prong segment
    // 3D track
    double maxEndResidual{2.5};       ///< [mm] largest RMS residual of the 3D ends to their 2D ends
    double minBranchLength{2.0};      ///< [mm] shorter branches: no three-prong track
    double minBranchSeparation{0.5};  ///< [track widths] smaller separation of the two branches (as minProngSeparation):
                                      ///< no three-prong track
    double maxDistance{10.0};         ///< [mm] truncation of the hit distance in the loss
    double vertexRange{5.0};          ///< [mm] refinement: vertex shift allowed, each coordinate
    double angleRange{0.3};           ///< [rad] refinement: direction change allowed
    double maxLengthChange{0.5};      ///< refinement: relative length change allowed
    double endPeakWindow{10.0};       ///< [mm] Bragg peak searched this far before the charge end;
                                      ///< the end is the half maximum of the falling edge after it
    double minProngSeparation{2.0};   ///< [track widths] end candidates: every two prongs separated in a raw image by at
                                      ///< least this (end of the shorter prong from the other prong / single-track width,
                                      ///< in the same projection, the largest over U/V/W; independent of drift velocity
                                      ///< and sampling rate; a branch along a track only absorbs its width)
    double maxLossRatio{0.9};         ///< three-prong kept if loss < maxLossRatio x two-prong loss ...
    double minProngAngle{0.25};       ///< [rad] ... every two prongs at least this far apart in 3D (human labels, HIgS 2026
                                      ///< 8.26 MeV: median 0.83 rad for 3 alphas, 0.21 rad for alpha + carbon candidates) ...
    // momentum balance of the three alphas (momenta from the prong lengths, range in the gas)
    double momentumSigma{30.0};       ///< [MeV/c] refinement of three prongs: loss + (|sum p - balance| / momentumSigma)^2
                                      ///< [mm^2]; <= 0: no constraint (also without gas conditions)
    double maxMomentumImbalance{40.0};///< [MeV/c] ... and |sum of the alpha momenta - balance| below this (HIgS 2026
                                      ///< 8.26 MeV: quartiles 4/8/12 MeV/c for 3 alphas, 17/75/120 for alpha + carbon
                                      ///< candidates); <= 0 or no gas conditions: no cut ...
    double maxTwoProngLoss{6.0};      ///< [mm^2] ... and, for a split from the branch angles only, the two-prong
                                      ///< loss below this (above: the two-prong fit itself failed)
    bool verbose{false};              ///< print the width profiles, 2D branches and 3D combination
  };

  struct Result {
    bool valid{false};        ///< a three-prong track was made and is better than the two-prong one
    Track3D track;            ///< the three-prong track (also when not valid, if one was made)
    int splitSegment{-1};     ///< segment of the input track that was split
    double splitPosition{0};  ///< [mm] split position from the vertex along that segment
    double loss2Prong{0};     ///< nearest-segment loss of the input track refitted as the three prongs (hits near either track)
    double loss3Prong{0};     ///< nearest-segment loss of the three-prong track (hits near either track)
    std::vector<std::pair<double,double>> projectionLosses; ///< (2-prong, 3-prong) losses in U, V, W
    std::string trigger;      ///< what split the segment: "growth", "dip" or "angle" (two branches about the vertex)
    double minProngSeparation{0};///< [track widths] smallest raw image separation of two of the three prongs (largest over U/V/W)
    double minProngAngle3D{0};///< [rad] smallest 3D angle between two of the three prongs
    double momentumImbalance{-1};///< [MeV/c] |sum of the alpha momenta - momentum balance|, -1 if not known
    double minCoverage{0};    ///< smallest fraction of a prong's 2D projection (longer than 3 mm) with hits along it
    std::string message;      ///< summary, or why no three-prong track was made
    std::string reason;       ///< why the three-prong track was not kept (empty if kept)
  };

  /// width profile of the hits along a segment in one projection
  struct WidthProfile {
    double binWidth{0};       ///< [mm] along the 3D segment
    std::vector<double> width;///< [mm] charge-weighted RMS of the hit distances
    std::vector<bool> valid;  ///< bin with enough charge
    std::vector<bool> dip;    ///< the charge profile across the track has two peaks with a dip between them
    double median(double maxPosition) const; ///< median of the valid bins below maxPosition; <0 if none
  };

  ThreeProngBuilder() = default;
  explicit ThreeProngBuilder(const Settings & aSettings) : mySettings(aSettings) {}

  const Settings & getSettings() const { return mySettings; }
  void setSettings(const Settings & aSettings) { mySettings = aSettings; }
  /// gas for the alpha momenta from the prong lengths (momentum balance)
  void setGasConditions(double pressure_mbar, double temperature_K);
  /// expected sum of the momenta of the three alphas [MeV/c], detector coordinates (beam momentum; default 0)
  void setMomentumBalance(const TVector3 & aMomentum) { myMomentumBalance = aMomentum; }
  const TVector3 & getMomentumBalance() const { return myMomentumBalance; }
  /// alpha momentum [MeV/c] for a range [mm]; -1 without gas conditions
  double alphaMomentum(double range) const;

  /// three-prong track from a two-prong track (hits and geometry from its segments)
  Result build(const Track3D & aTwoProngTrack) const;

  /// width profile of the segment hits in projection iDir; empty if the projection is too short
  WidthProfile getWidthProfile(const TrackSegment3D & aSegment, int iDir) const;

  /// first bin of growth above the baseline (see Settings), -1 if none
  int findGrowthBin(const WidthProfile & aProfile, double baseline) const;

  /// first bin of minDipBins consecutive bins with a dip in the charge profile across the track, -1 if none
  int findDipBin(const WidthProfile & aProfile) const;

  /// loss of a multi-segment track: in each U/V/W projection every hit counts for its nearest
  /// segment (distance to the finite 2D segment), charge weighted, truncated at maxDistance
  /// (farther hits count with maxDistance, so moving away from hits does not pay)
  static double nearestSegmentLoss(const std::vector<TrackSegment3D> & segments,
                                   const std::vector<Hit2DCollection> & recHits, double maxDistance);

  /// nearest-segment losses of two tracks over the hits within maxDistance of at least one of
  /// them (hits far from both, e.g. a noisy strip, count for neither)
  static std::pair<double,double> compareLosses(const std::vector<TrackSegment3D> & segmentsA,
                                                const std::vector<TrackSegment3D> & segmentsB,
                                                const std::vector<Hit2DCollection> & recHits, double maxDistance,
                                                std::vector<std::pair<double,double>> * projectionLosses = nullptr);

private:

  /// (charge, distance to the nearest finite 2D segment truncated at maxDistance) of every hit
  static std::vector<std::pair<double,double>> hitDistances(const std::vector<TrackSegment3D> & segments,
                                                            const std::vector<Hit2DCollection> & recHits,
                                                            double maxDistance);

  /// 2D end points of the two branches in one projection
  struct Branches2D {
    bool usable{false};       ///< hits on the split side
    bool ambiguous{false};    ///< one direction only: the branches overlap
    TVector3 vertex;          ///< 2D vertex (time, strip, 0)
    TVector3 direction[2];    ///< unit 2D directions
    TVector3 end[2];          ///< 2D end points
  };

  Branches2D findBranches2D(const TrackSegment3D & aSplitSegment, const TrackSegment3D & aOtherSegment,
                            int iDir, double splitPosition) const;

  /// 3D end points from the 2D branches; false if they do not determine them
  /// 3D end points of the two branches from their 2D end points
  struct EndCandidate {
    TVector3 ends[2];
    double rms{0};            ///< [mm] larger RMS residual of the two 3D ends to their 2D ends
    std::string projections;  ///< 2D ends used per U/V/W for each end, e.g. "01-/10L" (-: none, L: line)
  };

  /// 3D end point candidates: pairs of end points fitted to subsets of the 2D ends (see step 4)
  std::vector<EndCandidate> combineEnds(const GeometryTPC & aGeometry, const std::vector<Branches2D> & branches) const;

  /// decision (valid, reason) and summary message of a three-prong candidate
  void decide(Result & aResult) const;

  /// |sum of the alpha momenta of the segments - momentum balance| [MeV/c], -1 without gas conditions
  double momentumImbalance(const std::vector<TrackSegment3D> & segments) const;

  /// three-prong track for one split segment; false if none could be made
  /// (widths: single-track width per U/V/W projection, the unit of the prong separation; <=0: not known)
  bool buildForSplit(const Track3D & aTrack, int iSplit, double splitPosition,
                     const std::array<double,3> & widths, Result & aResult) const;

  /// fraction of the 1 mm bins along the 2D projection of the segment with a hit within 1.5 mm
  static double coverage(const TrackSegment3D & aSegment, int iDir);

  /// refinement of the vertex and directions (lengths fixed), then the lengths
  std::vector<TrackSegment3D> refine(const std::vector<TrackSegment3D> & segments) const;

  Settings mySettings;
  std::shared_ptr<IonRangeCalculator> myRangeCalculator; ///< alpha range -> energy (momentum balance)
  TVector3 myMomentumBalance;                           ///< [MeV/c] expected sum of the alpha momenta
};

#endif // TPCRECO_RECONSTRUCTION_THREE_PRONG_BUILDER_H_
