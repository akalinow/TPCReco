#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iostream>
#include <sstream>
#include <tuple>

#include <TH1F.h>
#include <TMatrixD.h>
#include <TVectorD.h>
#include <Fit/Fitter.h>
#include <Math/Functor.h>

#include "TPCReco/GeometryTPC.h"
#include "TPCReco/IonRangeCalculator.h"
#include "TPCReco/ThreeProngBuilder.h"

namespace {

  // 2D point (time, strip, 0) of a 3D point in projection iDir, as TrackSegment3D::get2DProjection
  TVector3 project(const GeometryTPC & aGeometry, int iDir, const TVector3 & aPoint){
    return TVector3(aPoint.Z(), aPoint*aGeometry.GetStripPitchVector3D(iDir), 0.0);
  }

  // signed distance of d from the 2D line along the unit vector t (positive to the left)
  double signedDistance(const TVector3 & t, const TVector3 & d){ return t.X()*d.Y() - t.Y()*d.X(); }

  // distance of d from the 2D ray from the origin along the unit vector u
  double rayDistance(const TVector3 & u, const TVector3 & d){
    const double lambda = d*u;
    return lambda<0 ? d.Mag() : std::abs(signedDistance(u, d));
  }

  // distance of the 2D point p from the finite 2D segment
  double segmentDistance(const TrackSegment2D & aSegment, const TVector3 & p){
    const TVector3 t = aSegment.getTangent().Unit();
    const double lambda = std::min(std::max((p - aSegment.getStart())*t, 0.0), aSegment.getLength());
    return (p - (aSegment.getStart() + lambda*t)).Mag();
  }

  // rec hits flattened per projection with the strip pitch vectors, for the fast loss
  struct ProjectedHits {
    std::array<std::vector<double>,3> time, strip, charge;
    std::array<double,3> pitchX{}, pitchY{};
  };
  ProjectedHits projectHits(const std::vector<Hit2DCollection> & recHits, const GeometryTPC & aGeometry){
    ProjectedHits result;
    for(int iDir=0;iDir<3 && iDir<int(recHits.size());++iDir){
      const TVector3 pitch = aGeometry.GetStripPitchVector3D(iDir);
      result.pitchX[iDir] = pitch.X();
      result.pitchY[iDir] = pitch.Y();
      for(const auto & aHit: recHits[iDir]){
        result.time[iDir].push_back(aHit.getPosTime());
        result.strip[iDir].push_back(aHit.getPosStrip());
        result.charge[iDir].push_back(std::abs(aHit.getCharge()));
      }
    }
    return result;
  }
  // nearest-segment loss (as ThreeProngBuilder::nearestSegmentLoss) of segments given by their 3D
  // end points: the 2D projections are (z, point.pitch), as TrackSegment3D::get2DProjection
  using EndPoints = std::vector<std::pair<TVector3,TVector3>>;
  double fastLoss(const EndPoints & segments, const ProjectedHits & hits, double maxDistance){
    const double maxDistance2 = maxDistance*maxDistance;
    double loss = 0.0, chargeSum = 0.0;
    struct Line { double x, y, ux, uy, length; };
    std::vector<Line> lines(segments.size());
    for(int iDir=0;iDir<3;++iDir){
      for(size_t k=0;k<segments.size();++k){
        const TVector3 & a = segments[k].first, & b = segments[k].second;
        const double ax = a.Z(), ay = a.X()*hits.pitchX[iDir] + a.Y()*hits.pitchY[iDir];
        const double bx = b.Z(), by = b.X()*hits.pitchX[iDir] + b.Y()*hits.pitchY[iDir];
        const double length = std::hypot(bx-ax, by-ay);
        lines[k] = {ax, ay, length>0 ? (bx-ax)/length : 0.0, length>0 ? (by-ay)/length : 0.0, length};
      }
      const auto & time = hits.time[iDir], & strip = hits.strip[iDir], & charge = hits.charge[iDir];
      for(size_t i=0;i<time.size();++i){
        double best = maxDistance2;
        for(const auto & l: lines){
          const double dx = time[i]-l.x, dy = strip[i]-l.y;
          const double lambda = std::min(std::max(dx*l.ux + dy*l.uy, 0.0), l.length);
          const double ex = dx - lambda*l.ux, ey = dy - lambda*l.uy;
          best = std::min(best, ex*ex + ey*ey);
        }
        loss += charge[i]*best;
        chargeSum += charge[i];
      }
    }
    return chargeSum>0 ? loss/chargeSum : 0.0;
  }

  // end of the charge along a profile (bins of binWidth from 0): from the maximum outwards to the
  // last bin above endThreshold x maximum (gaps up to maxGap allowed); then, on the profile smoothed
  // over 3 bins, the outermost local maximum before it (the Bragg peak of this track; not a higher
  // peak nearer to the vertex, where other tracks overlap), at most peakWindow before it, and the
  // half maximum of the falling edge after that peak, interpolated between bin centres (for an edge
  // smeared by diffusion the half maximum is at the true end). <0: empty profile
  double profileEnd(const std::vector<double> & profile, double binWidth, double endThreshold,
                    double maxGap, double peakWindow){
    if(profile.empty()) return -1;
    const int nBins = profile.size();
    const int maxBin = std::max_element(profile.begin(), profile.end()) - profile.begin();
    if(!(profile[maxBin]>0)) return -1;
    const double threshold = endThreshold*profile[maxBin];
    int lastBin = maxBin;
    double gap = 0.0;
    for(int iBin=maxBin+1;iBin<nBins;++iBin){
      if(profile[iBin]>=threshold){ lastBin = iBin; gap = 0.0; }
      else if((gap += binWidth)>maxGap) break;
    }
    std::vector<double> smooth(nBins, 0.0);
    for(int iBin=0;iBin<nBins;++iBin){
      int n = 0;
      for(int k=-1;k<=1;++k){
        if(iBin+k<0 || iBin+k>=nBins) continue;
        smooth[iBin] += profile[iBin+k];
        ++n;
      }
      smooth[iBin] /= n;
    }
    const int firstBin = std::max(0, lastBin - int(peakWindow/binWidth));
    int peakBin = lastBin;
    while(peakBin>firstBin && smooth[peakBin-1]>=smooth[peakBin]) --peakBin;
    const double halfMax = 0.5*smooth[peakBin];
    for(int iBin=peakBin+1;iBin<nBins;++iBin){
      if(smooth[iBin]>=halfMax) continue;
      const double previous = smooth[iBin-1], value = smooth[iBin];
      return (iBin-0.5 + (previous-halfMax)/(previous-value))*binWidth;
    }
    return (lastBin+1)*binWidth;
  }

  // two peaks (local maxima above peakFraction x maximum, at least minSeparation bins apart) with
  // a minimum between them below dipFraction x the lower peak
  bool hasDip(const std::vector<double> & profile, double peakFraction, int minSeparation, double dipFraction){
    const int n = profile.size();
    if(n<3) return false;
    const double maxValue = *std::max_element(profile.begin(), profile.end());
    if(!(maxValue>0)) return false;
    std::vector<int> peaks;
    for(int i=1;i<n-1;++i){
      if(profile[i]>profile[i-1] && profile[i]>=profile[i+1] && profile[i]>=peakFraction*maxValue) peaks.push_back(i);
    }
    for(size_t a=0;a<peaks.size();++a){
      for(size_t b=a+1;b<peaks.size();++b){
        if(peaks[b]-peaks[a]<minSeparation) continue;
        const double lower = std::min(profile[peaks[a]], profile[peaks[b]]);
        const double minimum = *std::min_element(profile.begin()+peaks[a], profile.begin()+peaks[b]);
        if(minimum<=dipFraction*lower) return true;
      }
    }
    return false;
  }

  // separation of two prongs from a common vertex in the raw images, in track widths: in each
  // projection the distance of the end of the prong shorter there from the other prong (2D
  // segment), divided by the track width in that projection (charge-weighted RMS of the hit
  // distances across a single track); the largest over the projections with a width. A ratio of
  // two lengths in the same image: independent of drift velocity and sampling rate, and of the
  // stretch of the time axis (which stretches the separation and the width alike). maxSeparation
  // if no projection has a width (nothing can be seen).
  constexpr double maxSeparation = 99.0;
  double widthSeparation(const GeometryTPC & aGeometry, const TVector3 & vertex, const TVector3 & endA,
                         const TVector3 & endB, const std::array<double,3> & widths){
    double best = -1;
    for(int iDir=0;iDir<3;++iDir){
      if(!(widths[iDir]>0)) continue;
      const TVector3 v = project(aGeometry, iDir, vertex);
      TVector3 a = project(aGeometry, iDir, endA) - v, b = project(aGeometry, iDir, endB) - v;
      a.SetZ(0); b.SetZ(0);
      if(a.Mag()>b.Mag()) std::swap(a, b);    // a: the shorter prong
      const double lengthB = b.Mag();
      double distance = a.Mag();
      if(lengthB>0){
        const TVector3 u = b*(1.0/lengthB);
        const double lambda = std::min(std::max(a*u, 0.0), lengthB);
        distance = (a - lambda*u).Mag();
      }
      best = std::max(best, distance/widths[iDir]);
    }
    return best<0 ? maxSeparation : best;
  }
  // smallest separation (in track widths) of two prongs from a common vertex (ends given)
  double minWidthSeparation(const GeometryTPC & aGeometry, const TVector3 & vertex, const std::vector<TVector3> & ends,
                            const std::array<double,3> & widths){
    double result = maxSeparation;
    for(size_t a=0;a<ends.size();++a){
      for(size_t b=a+1;b<ends.size();++b) result = std::min(result, widthSeparation(aGeometry, vertex, ends[a], ends[b], widths));
    }
    return result;
  }

  // unit principal axis (largest second moment about the origin) of charge-weighted 2D points,
  // oriented along their charge-weighted mean
  struct WeightedPoint { TVector3 d; double q; };
  TVector3 principalAxis(const std::vector<WeightedPoint> & points, const TVector3 & fallback){
    double a = 0, b = 0, c = 0;
    TVector3 mean;
    for(const auto & p: points){
      a += p.q*p.d.X()*p.d.X();
      b += p.q*p.d.X()*p.d.Y();
      c += p.q*p.d.Y()*p.d.Y();
      mean += p.q*p.d;
    }
    if(!(a+c>0)) return fallback;
    const double theta = 0.5*std::atan2(2*b, a-c);
    TVector3 axis(std::cos(theta), std::sin(theta), 0.0);
    if(axis*mean<0) axis *= -1;
    return axis;
  }
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void ThreeProngBuilder::setGasConditions(double pressure_mbar, double temperature_K){
  myRangeCalculator = std::make_shared<IonRangeCalculator>(gas_mixture_type::CO2, pressure_mbar, temperature_K);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
double ThreeProngBuilder::alphaMomentum(double range) const{
  if(!myRangeCalculator) return -1;
  if(!(range>0)) return 0;
  const double energy = myRangeCalculator->getIonEnergyMeV(pid_type::ALPHA, range);
  const double mass = myRangeCalculator->getIonMassMeV(pid_type::ALPHA);
  return std::sqrt(energy*energy + 2*mass*energy);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
double ThreeProngBuilder::momentumImbalance(const std::vector<TrackSegment3D> & segments) const{
  if(!myRangeCalculator) return -1;
  TVector3 sum;
  for(const auto & aSegment: segments) sum += alphaMomentum(aSegment.getLength())*aSegment.getTangent().Unit();
  return (sum - myMomentumBalance).Mag();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
double ThreeProngBuilder::WidthProfile::median(double maxPosition) const{

  std::vector<double> values;
  for(size_t iBin=0;iBin<width.size();++iBin){
    if(valid[iBin] && iBin*binWidth<maxPosition) values.push_back(width[iBin]);
  }
  if(values.empty()) return -1;
  std::nth_element(values.begin(), values.begin()+values.size()/2, values.end());
  return values[values.size()/2];
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::vector<std::pair<double,double>> ThreeProngBuilder::hitDistances(const std::vector<TrackSegment3D> & segments,
                                                                     const std::vector<Hit2DCollection> & recHits,
                                                                     double maxDistance){
  std::vector<std::pair<double,double>> result;
  for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
    if(iDir>=int(recHits.size())) break;
    std::vector<TrackSegment2D> projections;
    for(const auto & aSegment: segments) projections.push_back(aSegment.get2DProjection(iDir, 0, aSegment.getLength()));
    for(const auto & aHit: recHits.at(iDir)){
      const TVector3 aPoint(aHit.getPosTime(), aHit.getPosStrip(), 0.0);
      double best = maxDistance;
      for(const auto & aProjection: projections) best = std::min(best, segmentDistance(aProjection, aPoint));
      result.push_back({std::abs(aHit.getCharge()), best});
    }
  }
  return result;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
double ThreeProngBuilder::nearestSegmentLoss(const std::vector<TrackSegment3D> & segments,
                                             const std::vector<Hit2DCollection> & recHits, double maxDistance){
  double loss = 0.0, chargeSum = 0.0;
  for(const auto & [charge, distance]: hitDistances(segments, recHits, maxDistance)){
    loss += charge*distance*distance;
    chargeSum += charge;
  }
  return chargeSum>0 ? loss/chargeSum : 0.0;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::pair<double,double> ThreeProngBuilder::compareLosses(const std::vector<TrackSegment3D> & segmentsA,
                                                          const std::vector<TrackSegment3D> & segmentsB,
                                                          const std::vector<Hit2DCollection> & recHits,
                                                          double maxDistance,
                                                          std::vector<std::pair<double,double>> * projectionLosses){
  const auto distancesA = hitDistances(segmentsA, recHits, maxDistance);
  const auto distancesB = hitDistances(segmentsB, recHits, maxDistance);
  double lossA = 0.0, lossB = 0.0, chargeSum = 0.0;
  if(projectionLosses) projectionLosses->clear();
  size_t index = 0;
  for(size_t iDir=0;iDir<recHits.size() && iDir<3;++iDir){
    double projectionA = 0.0, projectionB = 0.0, projectionCharge = 0.0;
    for(size_t iHit=0;iHit<recHits[iDir].size() && index<distancesA.size() && index<distancesB.size();++iHit, ++index){
      const double charge = distancesA[index].first, dA = distancesA[index].second, dB = distancesB[index].second;
      if(dA>=maxDistance && dB>=maxDistance) continue; // far from both tracks: noise for both
      projectionA += charge*dA*dA;
      projectionB += charge*dB*dB;
      projectionCharge += charge;
    }
    lossA += projectionA;
    lossB += projectionB;
    chargeSum += projectionCharge;
    if(projectionLosses){
      projectionLosses->push_back(projectionCharge>0 ? std::make_pair(projectionA/projectionCharge, projectionB/projectionCharge)
                                                     : std::make_pair(0.0, 0.0));
    }
  }
  if(!(chargeSum>0)) return {0.0, 0.0};
  return {lossA/chargeSum, lossB/chargeSum};
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
ThreeProngBuilder::WidthProfile ThreeProngBuilder::getWidthProfile(const TrackSegment3D & aSegment, int iDir) const{

  WidthProfile aProfile;
  aProfile.binWidth = mySettings.widthBin;
  const double length = aSegment.getLength();
  if(!aSegment.getGeometry() || length<1E-3 || iDir>=int(aSegment.getRecHits().size())) return aProfile;

  const TrackSegment2D aProjection = aSegment.get2DProjection(iDir, 0, length);
  const double length2D = aProjection.getLength();
  if(length2D<mySettings.minProjLength || length2D<mySettings.minProjFraction*length) return aProfile;

  const TVector3 vertex2D = aProjection.getStart();
  const TVector3 tangent2D = aProjection.getTangent().Unit();
  const double maxPosition = (1+mySettings.widthRangeExtension)*length;
  const int nBins = std::max(1, int(std::ceil(maxPosition/mySettings.widthBin)));
  std::vector<double> sumQ(nBins, 0.0), sumQD(nBins, 0.0), sumQD2(nBins, 0.0);
  const int nTransverse = 2*int(std::ceil(mySettings.widthRadius/mySettings.transverseBin));
  std::vector<std::vector<double>> transverse(nBins, std::vector<double>(nTransverse, 0.0));
  for(const auto & aHit: aSegment.getRecHits().at(iDir)){
    const TVector3 d = TVector3(aHit.getPosTime(), aHit.getPosStrip(), 0.0) - vertex2D;
    const double lambda2D = d*tangent2D;
    if(lambda2D<0) continue;
    const double position = lambda2D*length/length2D;
    if(position>=maxPosition) continue;
    const double distance = signedDistance(tangent2D, d);
    if(std::abs(distance)>mySettings.widthRadius) continue;
    const int iBin = std::min(nBins-1, int(position/mySettings.widthBin));
    const double charge = std::abs(aHit.getCharge());
    sumQ[iBin] += charge;
    sumQD[iBin] += charge*distance;
    sumQD2[iBin] += charge*distance*distance;
    const int iTransverse = std::min(nTransverse-1, std::max(0, int((distance + mySettings.widthRadius)/mySettings.transverseBin)));
    transverse[iBin][iTransverse] += charge;
  }
  // charge profile across the track: smoothed with a Gaussian of the hit cell size across the
  // track (time bin x strip pitch cells; without smoothing the strip grid itself makes dips)
  const auto aGeometry = aSegment.getGeometry();
  const TVector3 normal2D(-tangent2D.Y(), tangent2D.X(), 0.0);
  const double cellAcross = std::abs(normal2D.X())*aGeometry->GetTimeBinWidth() + std::abs(normal2D.Y())*aGeometry->GetStripPitch();
  const double sigma = std::max(0.5*cellAcross, mySettings.transverseBin);
  const int halfKernel = int(std::ceil(3*sigma/mySettings.transverseBin));
  std::vector<double> kernel(2*halfKernel+1);
  for(int k=-halfKernel;k<=halfKernel;++k) kernel[k+halfKernel] = std::exp(-0.5*std::pow(k*mySettings.transverseBin/sigma, 2));
  const int minSeparation = int(std::ceil(std::max(mySettings.minDipSeparation, 1.5*cellAcross)/mySettings.transverseBin));
  const double maxQ = *std::max_element(sumQ.begin(), sumQ.end());
  aProfile.width.assign(nBins, 0.0);
  aProfile.valid.assign(nBins, false);
  aProfile.dip.assign(nBins, false);
  for(int iBin=0;iBin<nBins;++iBin){
    if(!(sumQ[iBin]>0) || sumQ[iBin]<mySettings.minBinChargeFraction*maxQ) continue;
    const double mean = sumQD[iBin]/sumQ[iBin];
    aProfile.width[iBin] = std::sqrt(std::max(0.0, sumQD2[iBin]/sumQ[iBin] - mean*mean));
    aProfile.valid[iBin] = true;
    std::vector<double> smooth(nTransverse, 0.0);
    for(int i=0;i<nTransverse;++i){
      for(int k=-halfKernel;k<=halfKernel;++k){
        if(i+k>=0 && i+k<nTransverse) smooth[i] += kernel[k+halfKernel]*transverse[iBin][i+k];
      }
    }
    aProfile.dip[iBin] = hasDip(smooth, mySettings.dipPeakFraction, minSeparation, mySettings.dipFraction);
  }
  return aProfile;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int ThreeProngBuilder::findGrowthBin(const WidthProfile & aProfile, double baseline) const{

  if(!(baseline>0)) return -1;
  const double threshold = std::max(mySettings.growthFactor*baseline, baseline + mySettings.minGrowth);
  int runStart = -1, runLength = 0;
  for(size_t iBin=0;iBin<aProfile.width.size();++iBin){
    if(aProfile.valid[iBin] && aProfile.width[iBin]>threshold){
      if(runLength==0) runStart = iBin;
      if(++runLength>=mySettings.minGrowthBins) return runStart;
    }
    else runLength = 0;
  }
  return -1;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int ThreeProngBuilder::findDipBin(const WidthProfile & aProfile) const{

  int runStart = -1, runLength = 0;
  for(size_t iBin=0;iBin<aProfile.dip.size();++iBin){
    if(aProfile.valid[iBin] && aProfile.dip[iBin]){
      if(runLength==0) runStart = iBin;
      if(++runLength>=mySettings.minDipBins) return runStart;
    }
    else runLength = 0;
  }
  return -1;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
ThreeProngBuilder::Branches2D ThreeProngBuilder::findBranches2D(const TrackSegment3D & aSplitSegment,
                                                                const TrackSegment3D & aOtherSegment, int iDir,
                                                                double splitPosition) const{
  Branches2D aResult;
  const auto aGeometry = aSplitSegment.getGeometry();
  if(!aGeometry || iDir>=int(aSplitSegment.getRecHits().size())) return aResult;

  // 2D directions of the split and the other segment; the reference direction t2: the split
  // segment, (nearly) perpendicular to this projection: opposite to the other segment
  const TVector3 pitch = aGeometry->GetStripPitchVector3D(iDir);
  auto direction2D = [&](const TrackSegment3D & aSegment){
    const TVector3 tangent = aSegment.getTangent().Unit();
    return TVector3(tangent.Z(), tangent*pitch, 0.0);
  };
  TVector3 t2 = direction2D(aSplitSegment);
  const double scale2D = t2.Mag();
  const TVector3 other2D = direction2D(aOtherSegment);
  const bool hasOtherDirection = other2D.Mag()>=0.05 && aOtherSegment.getLength()*other2D.Mag()>1.0;
  if(scale2D>=0.05) t2 *= 1.0/scale2D;
  else if(hasOtherDirection) t2 = -other2D.Unit();
  else t2 = TVector3(1, 0, 0);
  const TVector3 n2(-t2.Y(), t2.X(), 0.0);
  aResult.vertex = project(*aGeometry, iDir, aSplitSegment.getStart());

  // hits not explained by the other segment (farther than otherRadius from its 2D projection),
  // in all directions about the 2D vertex (short branches can be at a large angle to the split
  // segment in a projection); beyond rMin for the branch angles
  const TrackSegment2D otherProjection = aOtherSegment.get2DProjection(iDir, 0, aOtherSegment.getLength());
  const double rMin = std::max(mySettings.minBranchRadius, mySettings.splitRadiusFraction*splitPosition*scale2D);
  std::vector<WeightedPoint> front, far;
  for(const auto & aHit: aSplitSegment.getRecHits().at(iDir)){
    const TVector3 p(aHit.getPosTime(), aHit.getPosStrip(), 0.0);
    if(segmentDistance(otherProjection, p)<=mySettings.otherRadius) continue;
    const TVector3 d = p - aResult.vertex;
    const WeightedPoint aPoint{d, std::abs(aHit.getCharge())};
    front.push_back(aPoint);
    if(d.Mag()>=rMin) far.push_back(aPoint);
  }
  if(far.size()<3) return aResult;

  // charge-weighted angle histogram about the 2D vertex, angles in (-pi, pi] from t2; angles
  // within otherAngle of the other segment (its halo) are not used
  const int nBins = std::max(6, int(std::ceil(2*M_PI/mySettings.angleBin)));
  const double binWidth = 2*M_PI/nBins;
  std::vector<double> histo(nBins, 0.0), smooth(nBins, 0.0);
  auto angleOf = [&](const TVector3 & d){ return std::atan2(d*n2, d*t2); };
  auto directionOf = [&](double angle){ return std::cos(angle)*t2 + std::sin(angle)*n2; };
  auto angleDistance = [](double a, double b){ double d = std::fmod(std::abs(a-b), 2*M_PI); return std::min(d, 2*M_PI-d); };
  const double otherAngle = hasOtherDirection ? angleOf(other2D) : 0.0;
  for(const auto & p: far){
    const double angle = angleOf(p.d);
    if(hasOtherDirection && angleDistance(angle, otherAngle)<mySettings.otherAngle) continue;
    histo[std::min(nBins-1, std::max(0, int((angle + M_PI)/binWidth)))] += p.q;
  }
  for(int iBin=0;iBin<nBins;++iBin){
    for(int k=-2;k<=2;++k) smooth[iBin] += histo[(iBin+k+nBins)%nBins];
  }
  auto binAngle = [&](int iBin){ return -M_PI + (iBin+0.5)*binWidth; };
  const int peak1 = std::max_element(smooth.begin(), smooth.end()) - smooth.begin();
  if(!(smooth[peak1]>0)) return aResult;
  int peak2 = -1;
  for(int iBin=0;iBin<nBins;++iBin){
    if(angleDistance(binAngle(iBin), binAngle(peak1))<=mySettings.minBranchAngle) continue;
    const bool isLocalMax = smooth[iBin]>=smooth[(iBin-1+nBins)%nBins] && smooth[iBin]>=smooth[(iBin+1)%nBins];
    if(isLocalMax && smooth[iBin]>0 && (peak2<0 || smooth[iBin]>smooth[peak2])) peak2 = iBin;
  }
  aResult.ambiguous = peak2<0 || smooth[peak2]<mySettings.minSecondPeakFraction*smooth[peak1];

  // two lines through the 2D vertex: each hit counts for the nearer one
  TVector3 u[2] = {directionOf(binAngle(peak1)), directionOf(binAngle(peak2<0 ? peak1 : peak2))};
  if(!aResult.ambiguous){
    for(int iteration=0;iteration<5;++iteration){
      std::vector<WeightedPoint> group[2];
      for(const auto & p: far) group[rayDistance(u[0], p.d)<=rayDistance(u[1], p.d) ? 0 : 1].push_back(p);
      for(int k=0;k<2;++k) u[k] = principalAxis(group[k], u[k]);
    }
    aResult.ambiguous = u[0].Angle(u[1])<mySettings.minBranchAngle;
  }
  if(aResult.ambiguous) u[0] = u[1] = principalAxis(far, u[0]);
  aResult.direction[0] = u[0];
  aResult.direction[1] = u[1];

  // branch ends: charge along each branch (hits within branchRadius, nearer to it than to the
  // other branch) falls below endThreshold of its maximum; the profile is cut where the hits get
  // much wider (faint wide charge, e.g. another track) and at the longest allowed branch
  const double maxBranchLength = mySettings.maxBranchLengthFactor*std::max(aSplitSegment.getLength(), aOtherSegment.getLength());
  for(int k=0;k<2;++k){
    std::vector<std::array<double,3>> points; // (position along the branch, charge, distance from it)
    double maxLambda = 0.0;
    for(const auto & p: front){
      const double distance = rayDistance(u[k], p.d);
      if(distance>mySettings.branchRadius) continue;
      if(!aResult.ambiguous && rayDistance(u[1-k], p.d)<distance) continue;
      const double lambda = p.d*u[k];
      if(lambda<0 || lambda>maxBranchLength) continue;
      points.push_back({lambda, p.q, distance});
      maxLambda = std::max(maxLambda, lambda);
    }
    double endLambda = 0.0;
    if(!points.empty()){
      const int nProfileBins = int(maxLambda/mySettings.profileBin) + 1;
      std::vector<double> profile(nProfileBins, 0.0), width2(nProfileBins, 0.0);
      for(const auto & [lambda, q, distance]: points){
        const int iBin = std::min(nProfileBins-1, int(lambda/mySettings.profileBin));
        profile[iBin] += q;
        width2[iBin] += q*distance*distance;
      }
      const int maxBin = std::max_element(profile.begin(), profile.end()) - profile.begin();
      std::vector<double> widths;
      for(int iBin=0;iBin<=maxBin;++iBin){
        if(profile[iBin]>0) widths.push_back(std::sqrt(width2[iBin]/profile[iBin]));
      }
      if(!widths.empty()){
        std::nth_element(widths.begin(), widths.begin()+widths.size()/2, widths.end());
        const double maxWidth = mySettings.widthJumpFactor*widths[widths.size()/2];
        int nWide = 0;
        for(int iBin=maxBin+1;iBin<nProfileBins;++iBin){
          if(!(profile[iBin]>0)) continue;
          nWide = std::sqrt(width2[iBin]/profile[iBin])>maxWidth ? nWide+1 : 0;
          if(nWide==2){
            // cut at the first of the two wide bins
            int firstWide = iBin-1;
            while(firstWide>maxBin && !(profile[firstWide]>0)) --firstWide;
            profile.resize(std::max(maxBin+1, firstWide));
            break;
          }
        }
      }
      endLambda = std::max(0.0, profileEnd(profile, mySettings.profileBin, mySettings.endThreshold,
                                           mySettings.maxGap, mySettings.endPeakWindow));
    }
    aResult.end[k] = aResult.vertex + endLambda*u[k];
  }
  aResult.usable = true;
  return aResult;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::vector<ThreeProngBuilder::EndCandidate> ThreeProngBuilder::combineEnds(const GeometryTPC & aGeometry,
                                                                            const std::vector<Branches2D> & branches) const{

  // linear least squares for one end point: rows (a, rhs), a.E = rhs
  struct Row { TVector3 a; double rhs; };
  auto solve = [](const std::vector<Row> & rows, TVector3 & solution, double & chi2){
    if(rows.size()<3) return false;
    TMatrixD normal(3,3);
    TVectorD rhs(3);
    for(const auto & row: rows){
      for(int i=0;i<3;++i){
        rhs(i) += row.a[i]*row.rhs;
        for(int j=0;j<3;++j) normal(i,j) += row.a[i]*row.a[j];
      }
    }
    double determinant = 0.0;
    normal.Invert(&determinant);
    if(!(std::abs(determinant)>1E-6)) return false;
    const TVectorD x = normal*rhs;
    solution.SetXYZ(x(0), x(1), x(2));
    chi2 = 0.0;
    for(const auto & row: rows) chi2 += std::pow(row.a*solution - row.rhs, 2);
    return true;
  };

  // single 3D end points: for every usable projection either one of its 2D ends (resolved
  // projection), the line of its branches (ambiguous projection) or nothing; at least 4 equations
  // (overdetermined: the times of the 2D ends must agree), at least one 2D end
  struct EndOption { TVector3 end; double rms{0}; std::vector<int> uses; }; // uses[iDir]: -1 none, 0/1 2D end, 2 line
  std::vector<int> usable;
  for(size_t iDir=0;iDir<branches.size();++iDir){
    if(branches[iDir].usable) usable.push_back(iDir);
  }
  std::vector<EndOption> options;
  std::vector<int> choice(usable.size(), -1);
  std::function<void(size_t)> enumerate = [&](size_t index){
    if(index<usable.size()){
      const int iDir = usable[index];
      const std::vector<int> values = branches[iDir].ambiguous ? std::vector<int>{-1, 2} : std::vector<int>{-1, 0, 1};
      for(int value: values){
        choice[index] = value;
        enumerate(index+1);
      }
      return;
    }
    std::vector<Row> rows;
    int nEnds = 0;
    EndOption anOption;
    anOption.uses.assign(branches.size(), -1);
    for(size_t i=0;i<usable.size();++i){
      const int iDir = usable[i];
      const TVector3 pitch = aGeometry.GetStripPitchVector3D(iDir);
      anOption.uses[iDir] = choice[i];
      if(choice[i]==0 || choice[i]==1){
        const TVector3 & end2D = branches[iDir].end[choice[i]];
        rows.push_back({TVector3(0, 0, 1), end2D.X()});                     // time
        rows.push_back({TVector3(pitch.X(), pitch.Y(), 0), end2D.Y()});     // strip coordinate
        ++nEnds;
      }
      else if(choice[i]==2){
        // on the 2D line of the (overlapping) branches: n.(projection(E) - vertex2D) = 0
        const TVector3 & u = branches[iDir].direction[0];
        const TVector3 n(-u.Y(), u.X(), 0.0);
        rows.push_back({TVector3(n.Y()*pitch.X(), n.Y()*pitch.Y(), n.X()), n*branches[iDir].vertex});
      }
    }
    if(nEnds<1 || rows.size()<4) return;
    double chi2 = 0.0;
    if(!solve(rows, anOption.end, chi2)) return;
    anOption.rms = std::sqrt(chi2/rows.size());
    if(anOption.rms<=mySettings.maxEndResidual) options.push_back(anOption);
  };
  enumerate(0);

  // pairs of end points that do not share a 2D end
  std::vector<EndCandidate> candidates;
  for(size_t a=0;a<options.size();++a){
    for(size_t b=a+1;b<options.size();++b){
      bool shared = false;
      for(size_t iDir=0;iDir<branches.size();++iDir){
        const int ua = options[a].uses[iDir], ub = options[b].uses[iDir];
        shared = shared || (ua==ub && (ua==0 || ua==1));
      }
      if(shared) continue;
      EndCandidate aCandidate;
      aCandidate.ends[0] = options[a].end;
      aCandidate.ends[1] = options[b].end;
      aCandidate.rms = std::max(options[a].rms, options[b].rms);
      auto describe = [](const std::vector<int> & uses){
        std::string text;
        for(int u: uses) text += u<0 ? "-" : (u==2 ? "L" : std::to_string(u));
        return text;
      };
      aCandidate.projections = describe(options[a].uses) + "/" + describe(options[b].uses);
      candidates.push_back(aCandidate);
    }
  }
  if(mySettings.verbose){
    std::cout<<"ThreeProngBuilder: "<<options.size()<<" single 3D end points, "<<candidates.size()<<" pairs"<<std::endl;
  }
  return candidates;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
double ThreeProngBuilder::coverage(const TrackSegment3D & aSegment, int iDir){

  if(!aSegment.getGeometry() || iDir>=int(aSegment.getRecHits().size())) return 1.0;
  const TrackSegment2D aProjection = aSegment.get2DProjection(iDir, 0, aSegment.getLength());
  const double length2D = aProjection.getLength();
  const int nBins = int(length2D);
  if(nBins<1) return 1.0;
  const TVector3 t2 = aProjection.getTangent().Unit();
  std::vector<bool> filled(nBins, false);
  for(const auto & aHit: aSegment.getRecHits().at(iDir)){
    const TVector3 d = TVector3(aHit.getPosTime(), aHit.getPosStrip(), 0.0) - aProjection.getStart();
    const double lambda = d*t2;
    if(lambda<0 || lambda>=nBins || std::abs(signedDistance(t2, d))>1.5) continue;
    filled[int(lambda)] = true;
  }
  return double(std::count(filled.begin(), filled.end(), true))/nBins;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::vector<TrackSegment3D> ThreeProngBuilder::refine(const std::vector<TrackSegment3D> & segments) const{

  if(segments.empty()) return segments;
  const std::vector<Hit2DCollection> & recHits = segments.front().getRecHits();
  const TVector3 vertex0 = segments.front().getStart();
  const size_t nSegments = segments.size();
  std::vector<double> lengths;
  std::vector<TVector3> t0, e1, e2;
  for(const auto & aSegment: segments){
    lengths.push_back(aSegment.getLength());
    t0.push_back(aSegment.getTangent().Unit());
    e1.push_back(t0.back().Orthogonal().Unit());
    e2.push_back(t0.back().Cross(e1.back()));
  }

  // parameters: vertex (x, y, z), then two small rotations of each direction (no singularity
  // along z, as the TANGENT_ROTATION fit of Track3D); lengths fixed
  const unsigned int nParams = 3 + 2*nSegments;
  std::vector<double> start(nParams, 0.0);
  start[0] = vertex0.X(); start[1] = vertex0.Y(); start[2] = vertex0.Z();
  auto makeEndPoints = [&](const double *par){
    EndPoints result(nSegments);
    const TVector3 aVertex(par[0], par[1], par[2]);
    for(size_t k=0;k<nSegments;++k){
      const TVector3 aTangent = (t0[k] + par[3+2*k]*e1[k] + par[4+2*k]*e2[k]).Unit();
      result[k] = {aVertex, aVertex + lengths[k]*aTangent};
    }
    return result;
  };
  auto makeSegments = [&](const double *par){
    std::vector<TrackSegment3D> result = segments;
    const EndPoints ends = makeEndPoints(par);
    for(size_t k=0;k<nSegments;++k) result[k].setStartEnd(ends[k].first, ends[k].second);
    return result;
  };
  if(!segments.front().getGeometry()) return segments;
  // the fit function works on the end points (no TrackSegment3D, whose setStartEnd recomputes its
  // own line-fit loss over all hits)
  const ProjectedHits projected = projectHits(recHits, *segments.front().getGeometry());
  // three prongs (alphas): momentum balance, momenta from the (fixed) lengths
  std::vector<double> momenta;
  if(nSegments==3 && mySettings.momentumSigma>0 && myRangeCalculator){
    for(double length: lengths) momenta.push_back(alphaMomentum(length));
  }
  std::function<double(const double*)> lossFunction = [&](const double *par){
    const EndPoints ends = makeEndPoints(par);
    double loss = fastLoss(ends, projected, mySettings.maxDistance);
    if(momenta.size()){
      TVector3 sum;
      for(size_t k=0;k<nSegments;++k) sum += momenta[k]*(ends[k].second - ends[k].first).Unit();
      loss += (sum - myMomentumBalance).Mag2()/std::pow(mySettings.momentumSigma, 2);
    }
    return loss;
  };
  const double initialLoss = lossFunction(start.data());

  ROOT::Fit::Fitter aFitter;
  aFitter.Config().MinimizerOptions().SetMinimizerType("Minuit2");
  aFitter.Config().MinimizerOptions().SetPrintLevel(0);
  ROOT::Math::Functor fcn(lossFunction, nParams);
  aFitter.SetFCN(fcn, start.data());
  for(unsigned int iPar=0;iPar<nParams;++iPar){
    auto & settings = aFitter.Config().ParSettings(iPar);
    const double range = iPar<3 ? mySettings.vertexRange : mySettings.angleRange;
    settings.SetValue(start[iPar]);
    settings.SetStepSize(range/10);
    settings.SetLimits(start[iPar]-range, start[iPar]+range);
  }
  std::vector<TrackSegment3D> fitted = segments;
  if(aFitter.FitFCN() && aFitter.Result().MinFcnValue()<initialLoss){
    fitted = makeSegments(aFitter.Result().GetParams());
  }

  // lengths: in each projection, the end of the charge along the 2D projection of the prong
  // (searched up to (1 + maxLengthChange) x the length; hits within branchRadius, nearer to it than
  // to the other prongs), see profileEnd; the median over the projections, so that noise in one
  // projection (e.g. a noisy strip) does not move the end. Changes above maxLengthChange: kept.
  const auto aGeometry = segments.front().getGeometry();
  const std::vector<TrackSegment3D> current = fitted;
  for(size_t k=0;k<nSegments && aGeometry;++k){
    const TVector3 aVertex = current[k].getStart();
    const TVector3 aTangent = current[k].getTangent().Unit();
    const double length = current[k].getLength();
    if(length<1E-3) continue;
    const double searchLength = (1+mySettings.maxLengthChange)*length;
    TrackSegment3D aLonger = current[k];
    aLonger.setStartEnd(aVertex, aVertex + searchLength*aTangent);
    std::vector<double> projectionLengths;
    for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
      if(iDir>=int(recHits.size())) break;
      const TrackSegment2D aProjection = aLonger.get2DProjection(iDir, 0, searchLength);
      const double length2D = aProjection.getLength();
      if(length2D<1.0 || length2D<mySettings.minProjFraction*searchLength) continue;
      std::vector<TrackSegment2D> others;
      for(size_t j=0;j<nSegments;++j){
        if(j!=k) others.push_back(current[j].get2DProjection(iDir, 0, current[j].getLength()));
      }
      const TVector3 t2 = aProjection.getTangent().Unit();
      const int nProfileBins = int(length2D/mySettings.profileBin) + 1;
      std::vector<double> profile(nProfileBins, 0.0);
      for(const auto & aHit: recHits.at(iDir)){
        const TVector3 p(aHit.getPosTime(), aHit.getPosStrip(), 0.0);
        const TVector3 d = p - aProjection.getStart();
        const double lambda = d*t2;
        if(lambda<0 || lambda>length2D) continue;
        const double distance = std::abs(signedDistance(t2, d));
        if(distance>mySettings.branchRadius) continue;
        bool nearerOther = false;
        for(const auto & anOther: others) nearerOther = nearerOther || segmentDistance(anOther, p)<distance;
        if(nearerOther) continue;
        profile[std::min(nProfileBins-1, int(lambda/mySettings.profileBin))] += std::abs(aHit.getCharge());
      }
      const double end2D = profileEnd(profile, mySettings.profileBin, mySettings.endThreshold,
                                      mySettings.maxGap, mySettings.endPeakWindow*length2D/searchLength);
      if(end2D>0) projectionLengths.push_back(end2D*searchLength/length2D);
    }
    if(projectionLengths.empty()) continue;
    std::sort(projectionLengths.begin(), projectionLengths.end());
    const size_t n = projectionLengths.size();
    const double newLength = n%2 ? projectionLengths[n/2] : 0.5*(projectionLengths[n/2-1] + projectionLengths[n/2]);
    if(std::abs(newLength/length-1)>mySettings.maxLengthChange) continue;
    fitted[k].setStartEnd(aVertex, aVertex + newLength*aTangent);
  }
  return fitted;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool ThreeProngBuilder::buildForSplit(const Track3D & aTrack, int iSplit, double splitPosition,
                                      const std::array<double,3> & widths, Result & aResult) const{

  const auto & segments = aTrack.getSegments();
  const TrackSegment3D & aSplitSegment = segments.at(iSplit);
  const TrackSegment3D & aOtherSegment = segments.at(1-iSplit);

  std::vector<Branches2D> branches;
  for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
    branches.push_back(findBranches2D(aSplitSegment, aOtherSegment, iDir, splitPosition));
  }
  if(mySettings.verbose){
    for(size_t iDir=0;iDir<branches.size();++iDir){
      const auto & b = branches[iDir];
      std::cout<<"ThreeProngBuilder: projection "<<iDir<<(b.usable ? "" : " not usable");
      if(b.usable){
        std::cout<<(b.ambiguous ? " ambiguous" : "")<<", 2D vertex ("<<b.vertex.X()<<", "<<b.vertex.Y()<<")";
        for(int k=0;k<2;++k) std::cout<<", end "<<k<<" ("<<b.end[k].X()<<", "<<b.end[k].Y()<<")";
      }
      std::cout<<std::endl;
    }
  }
  const std::vector<EndCandidate> candidates = combineEnds(*aSplitSegment.getGeometry(), branches);
  if(candidates.empty()){
    aResult.message = "branches not resolved in any projection";
    return false;
  }

  // the candidate whose three prongs describe the hits of all projections best
  const TVector3 vertex = aSplitSegment.getStart();
  auto makeProngs = [&](const EndCandidate & aCandidate){
    std::vector<TrackSegment3D> result(3, aSplitSegment);
    result[0].setStartEnd(vertex, aOtherSegment.getEnd());
    result[1].setStartEnd(vertex, aCandidate.ends[0]);
    result[2].setStartEnd(vertex, aCandidate.ends[1]);
    return result;
  };
  const GeometryTPC & aGeometry = *aSplitSegment.getGeometry();
  const ProjectedHits projected = projectHits(aSplitSegment.getRecHits(), aGeometry);
  // only candidates whose prongs are separated in the raw images (a branch along the other segment
  // has a low loss only because it shares its hits) and not longer than the longest allowed branch
  const double maxBranchLength = mySettings.maxBranchLengthFactor*std::max(aSplitSegment.getLength(), aOtherSegment.getLength());
  const EndCandidate * bestCandidate = nullptr;
  double bestLoss = 0.0;
  int nRejected = 0;
  for(const auto & aCandidate: candidates){
    const EndPoints ends = {{vertex, aOtherSegment.getEnd()}, {vertex, aCandidate.ends[0]}, {vertex, aCandidate.ends[1]}};
    const double separation = minWidthSeparation(aGeometry, vertex, {aOtherSegment.getEnd(), aCandidate.ends[0], aCandidate.ends[1]},
                                                 widths);
    const bool tooLong = (aCandidate.ends[0]-vertex).Mag()>maxBranchLength || (aCandidate.ends[1]-vertex).Mag()>maxBranchLength;
    const bool allowed = separation>=mySettings.minProngSeparation && !tooLong;
    const double loss = allowed ? fastLoss(ends, projected, mySettings.maxDistance) : -1;
    if(mySettings.verbose){
      std::cout<<"ThreeProngBuilder: candidate "<<aCandidate.projections<<" (2D ends used per U/V/W; RMS residual "
               <<aCandidate.rms<<" mm): separation "<<separation<<" widths"<<(tooLong ? ", too long" : "")
               <<(allowed ? ", loss " + std::to_string(loss) : std::string(": not used"))<<std::endl;
    }
    if(!allowed){ ++nRejected; continue; }
    if(!bestCandidate || loss<bestLoss){
      bestCandidate = &aCandidate;
      bestLoss = loss;
    }
  }
  if(!bestCandidate){
    aResult.message = "all "+std::to_string(nRejected)+" end candidates parallel or too long";
    return false;
  }
  std::vector<TrackSegment3D> prongs = makeProngs(*bestCandidate);
  auto checkBranches = [&](const std::vector<TrackSegment3D> & aProngs){
    if(aProngs[1].getLength()<mySettings.minBranchLength || aProngs[2].getLength()<mySettings.minBranchLength){
      aResult.message = "branch too short";
      return false;
    }
    if(widthSeparation(aGeometry, aProngs[1].getStart(), aProngs[1].getEnd(), aProngs[2].getEnd(),
                       widths)<mySettings.minBranchSeparation){
      aResult.message = "branches (nearly) parallel";
      return false;
    }
    return true;
  };
  if(!checkBranches(prongs)) return false;
  prongs = refine(prongs);
  if(!checkBranches(prongs)) return false;

  for(auto & aProng: prongs){
    aProng.setPID(pid_type::ALPHA);
    aProng.setDiffusion(aSplitSegment.getDiffusion());
  }
  std::sort(prongs.begin(), prongs.end(),
            [](const TrackSegment3D & a, const TrackSegment3D & b){ return a.getLength()>b.getLength(); });
  aResult.track = Track3D();
  for(const auto & aProng: prongs) aResult.track.addSegment(aProng);
  aResult.splitSegment = iSplit;
  aResult.splitPosition = splitPosition;
  // nearest-segment loss of the prongs, to choose between the splits of the two segments; the
  // comparison with the two-prong track is made in build() (only for prongs that are not parallel)
  EndPoints prongEnds;
  for(const auto & aProng: prongs) prongEnds.push_back({aProng.getStart(), aProng.getEnd()});
  aResult.loss3Prong = fastLoss(prongEnds, projected, mySettings.maxDistance);
  // the prongs of the refined track have a common vertex (the start of each)
  aResult.minProngSeparation = minWidthSeparation(aGeometry, prongs[0].getStart(),
                                                  {prongs[0].getEnd(), prongs[1].getEnd(), prongs[2].getEnd()}, widths);
  aResult.minProngAngle3D = M_PI;
  aResult.minCoverage = 1.0;
  for(size_t a=0;a<prongs.size();++a){
    for(size_t b=a+1;b<prongs.size();++b) aResult.minProngAngle3D = std::min(aResult.minProngAngle3D, prongs[a].getTangent().Angle(prongs[b].getTangent()));
    for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
      if(prongs[a].get2DProjection(iDir, 0, prongs[a].getLength()).getLength()<3.0) continue;
      aResult.minCoverage = std::min(aResult.minCoverage, coverage(prongs[a], iDir));
    }
  }
  return true;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void ThreeProngBuilder::decide(Result & aResult) const{

  // decision: prongs not parallel, better than the two-prong track, and, for a split made only from
  // the branch angles about the vertex (the weakest trigger), the two-prong fit itself not failed
  aResult.valid = false;
  aResult.momentumImbalance = momentumImbalance(aResult.track.getSegments());
  if(aResult.minProngAngle3D>=mySettings.minProngAngle){
    const bool twoProngFailed = aResult.trigger=="angle" && aResult.loss2Prong>mySettings.maxTwoProngLoss;
    const bool notBalanced = mySettings.maxMomentumImbalance>0 && aResult.momentumImbalance>=mySettings.maxMomentumImbalance;
    aResult.valid = aResult.loss3Prong<mySettings.maxLossRatio*aResult.loss2Prong && !twoProngFailed && !notBalanced;
    aResult.reason = aResult.valid ? "" : twoProngFailed ? "two-prong fit failed" :
                     notBalanced ? "momentum not balanced" : "not enough improvement";
  }
  else aResult.reason = "prongs (nearly) parallel";
  std::ostringstream summary;
  summary<<"segment "<<aResult.splitSegment<<" split at "<<aResult.splitPosition<<" mm";
  if(!aResult.projectionLosses.empty()){
    summary<<", loss "<<aResult.loss2Prong<<" (2-prong) -> "<<aResult.loss3Prong<<" (3-prong), U/V/W:";
    for(const auto & [loss2, loss3]: aResult.projectionLosses) summary<<" "<<std::to_string(loss2).substr(0,4)<<"->"<<std::to_string(loss3).substr(0,4);
  }
  summary<<", trigger "<<aResult.trigger;
  if(aResult.momentumImbalance>=0) summary<<", momentum imbalance "<<std::to_string(aResult.momentumImbalance).substr(0,5)<<" MeV/c";
  summary<<", min prong separation "<<std::to_string(aResult.minProngSeparation).substr(0,4)
         <<" widths (3D angle "<<std::to_string(aResult.minProngAngle3D).substr(0,4)<<" rad), min coverage "<<std::to_string(aResult.minCoverage).substr(0,4)
         <<(aResult.valid ? "" : ": " + aResult.reason);
  aResult.message = summary.str();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
ThreeProngBuilder::Result ThreeProngBuilder::build(const Track3D & aTwoProngTrack) const{

  Result aResult;
  const auto & segments = aTwoProngTrack.getSegments();
  if(segments.size()!=2){
    aResult.message = "not a two-prong track";
    return aResult;
  }
  if(!segments.front().getGeometry() || segments.front().getRecHits().size()<3){
    aResult.message = "no geometry or rec hits";
    return aResult;
  }

  // width profiles; baseline per projection: the smallest median width of the segments (the width
  // of a single track, also the unit of the prong separation)
  std::vector<std::vector<WidthProfile>> profiles(2);
  std::array<double,3> baseline = {-1, -1, -1};
  for(int iSegment=0;iSegment<2;++iSegment){
    for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
      profiles[iSegment].push_back(getWidthProfile(segments[iSegment], iDir));
      const double median = profiles[iSegment].back().median(segments[iSegment].getLength());
      if(median>0 && (baseline[iDir]<0 || median<baseline[iDir])) baseline[iDir] = median;
    }
  }

  // split each segment whose width grows; keep the three-prong track with the smallest loss
  bool made = false;
  std::vector<TrackSegment3D> twoProngs; // two-prong track refitted as the prongs, made with the first candidate
  std::ostringstream messages;
  for(int iSegment=0;iSegment<2;++iSegment){
    double splitPosition = -1;
    std::string trigger;
    for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
      const int growthBin = findGrowthBin(profiles[iSegment][iDir], baseline[iDir]);
      const int dipBin = findDipBin(profiles[iSegment][iDir]);
      for(const int iBin: {growthBin, dipBin}){
        if(iBin<0) continue;
        const double position = iBin*mySettings.widthBin;
        if(splitPosition<0 || position<splitPosition){
          splitPosition = position;
          trigger = iBin==growthBin ? "growth" : "dip";
        }
      }
    }
    if(mySettings.verbose){
      for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
        const auto & aProfile = profiles[iSegment][iDir];
        std::cout<<"ThreeProngBuilder: segment "<<iSegment<<" projection "<<iDir<<" baseline "<<baseline[iDir]
                 <<" growth bin "<<findGrowthBin(aProfile, baseline[iDir])<<" dip bin "<<findDipBin(aProfile)<<", widths:";
        for(size_t iBin=0;iBin<aProfile.width.size();++iBin){
          std::cout<<" "<<(aProfile.valid[iBin] ? std::to_string(aProfile.width[iBin]).substr(0,4) + (aProfile.dip[iBin] ? "^" : "")
                                                 : std::string("-"));
        }
        std::cout<<std::endl;
      }
    }
    // no growth or dip along the segment (e.g. short branches at a large angle to it in a
    // projection): split at the vertex if two branches are seen about it in a projection
    if(splitPosition<0){
      for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
        const Branches2D aBranches = findBranches2D(segments[iSegment], segments[1-iSegment], iDir, 0.0);
        if(aBranches.usable && !aBranches.ambiguous){ splitPosition = 0.0; trigger = "angle"; }
      }
      if(mySettings.verbose && splitPosition==0.0){
        std::cout<<"ThreeProngBuilder: segment "<<iSegment<<": two branches about the vertex"<<std::endl;
      }
    }
    if(splitPosition<0) continue;
    Result aCandidate; // fresh: not a copy of the best candidate so far (its decision would be inherited)
    aCandidate.trigger = trigger;
    // unit of the prong separation: the width of the segment that is not split (a single track),
    // in projections where it has none the smallest median width
    std::array<double,3> widths = baseline;
    for(int iDir=definitions::projection_type::DIR_U;iDir<=definitions::projection_type::DIR_W;++iDir){
      const double median = profiles[1-iSegment][iDir].median(segments[1-iSegment].getLength());
      if(median>0) widths[iDir] = median;
    }
    if(mySettings.verbose){
      std::cout<<"ThreeProngBuilder: segment "<<iSegment<<" split, track widths U/V/W: "
               <<widths[0]<<" "<<widths[1]<<" "<<widths[2]<<" mm"<<std::endl;
    }
    if(!buildForSplit(aTwoProngTrack, iSegment, splitPosition, widths, aCandidate)){
      messages<<"segment "<<iSegment<<" split at "<<splitPosition<<" mm: "<<aCandidate.message<<"; ";
      continue;
    }
    // losses of the two-prong track and the candidate over the hits near either track (far from
    // both, e.g. a noisy strip: noise for both); the two-prong track refitted with the same freedom
    // as the three prongs (common vertex, independent directions, lengths from the charge: a kink
    // between the two prongs or a misfit of the straight line is not a third prong), once per event
    if(twoProngs.empty()) twoProngs = refine(std::vector<TrackSegment3D>(segments.begin(), segments.end()));
    std::tie(aCandidate.loss2Prong, aCandidate.loss3Prong) = compareLosses(twoProngs, aCandidate.track.getSegments(),
                                                                           segments.front().getRecHits(), mySettings.maxDistance,
                                                                           &aCandidate.projectionLosses);
    // kept: the candidate with the smaller loss (before the decision: a valid split of the other
    // segment does not replace a better-fitting rejected one)
    if(!made || aCandidate.loss3Prong<aResult.loss3Prong){
      aResult = aCandidate;
      made = true;
    }
  }
  if(!made){
    aResult.message = messages.str().empty() ? "no width growth after the vertex" : messages.str();
    return aResult;
  }
  decide(aResult);
  return aResult;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
