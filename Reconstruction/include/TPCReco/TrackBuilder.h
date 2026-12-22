#ifndef _TrackBuilder_H_
#define _TrackBuilder_H_

#include <string>
#include <vector>
#include <memory>
#include <tuple>

#include <boost/property_tree/ptree.hpp>

#include <Fit/Fitter.h>

#include "TPCReco/TrackSegment2D.h"
#include "TPCReco/TrackSegment3D.h"
#include "TPCReco/Track3D.h"
#include "TPCReco/RecHitBuilder.h"
#include "TPCReco/ImageDeconvolver.h"
#include "TPCReco/dEdxFitter.h"
#include "TPCReco/ChargeProfileBuilder.h"
#include "TPCReco/ThreeProngBuilder.h"
#include "TPCReco/GainTable.h"
#include "TPCReco/IonRangeCalculator.h"
#include "TPCReco/MLTrackBuilder.h"
                
#include "TPCReco/EventTPC.h"
#include "TPCReco/EventInfo.h"

class TH2D;
class TF1;
class TTree;
class TFile;

class GeometryTPC;
class SigClusterTPC;

class TrackBuilder {
public:
  
  TrackBuilder(boost::property_tree::ptree& myConfig);
  
  ~TrackBuilder();

  void setEvent(std::shared_ptr<EventTPC> aEvent);

  void setGeometry(std::shared_ptr<GeometryTPC> aGeometryPtr);

  void reconstruct();

  const TH2D & getCluster2D(int iDir) const;

  const TH2D & getRecHits2D(int iDir) const;

  const TH1D & getRecHitsTimeProjection() const;

  const TH2D & getHoughTransform(int iDir) const;
  
  const TrackSegment2D & getSegment2D(int iDir, unsigned int iTrack=0) const;

  void getSegment2DCollectionFromGUI(const std::vector<double> & segmentsXY);

  /// a given track (e.g. a clicked track read back from the output file) as the current clicked
  /// track: its segment end points and particle types, with the rec hits and geometry of the
  /// current event, for the clicked-track fits (fitClickedTwoProngdEdx, fitLongestSegmentdEdx)
  void setClickedTrack(const Track3D & aTrack);
  
  const TrackSegment3D & getSegment3DSeed() const;

  const Track3D & getTrack3D(unsigned int iSegment) const;

  TF1 getdEdx() const {return mydEdxFitter.getFittedModel();};

  /// Richardson-Lucy deconvolution of the clean cluster on/off (also at run time, e.g. from a GUI);
  /// switching it on reads reconstruction.deconvolutionResponseFile the first time. Returns false
  /// when it could not be switched on (no response). Applies from the next reconstruct().
  bool setDeconvolution(bool enable);
  bool isDeconvolutionEnabled() const { return deconvolutionEnabled; }
  /// a response file is configured (reconstruction.deconvolutionResponseFile)
  bool hasDeconvolutionResponseFile() const { return !myDeconvolutionResponseFile.empty(); }

  /// charge profile fitted by the dE/dx fit of the current event (fit coordinates, normalised),
  /// for drawing with getdEdx(); empty when the event has no dE/dx fit
  const TH1F & getdEdxHisto() const { return mydEdxHisto; }

  /// dE/dx fit, as in the automatic reconstruction, of the charge profile of the longest segment
  /// of the current track (e.g. a clicked 3-prong track; only the hits nearest to it among the
  /// segments), with the alpha hypothesis only. The
  /// profile starts at the vertex (the segment start): the orientation is kept and the vertex is
  /// constrained to it. The track is not
  /// changed; getdEdx() and getdEdxHisto() give the fit. Returns the fitted hypothesis.
  pid_type fitLongestSegmentdEdx();

  /// A shorter alpha of the same event is the end part of the longest one: its charge profile
  /// (from its vertex), in charge/mm per projection in the units of the longest alpha's fit, shifted
  /// by delta lies on the dE/dx fit of the longest segment (fitLongestSegmentdEdx). delta is scanned
  /// and a scale fitted within +-30% (a free scale fits any part of a featureless curve); the first
  /// min(4 mm, 40% of the length) are not used (other prongs near the vertex); only the hits nearest
  /// to it among the segments of the current track (overlapping prongs share the charge). The length from
  /// dE/dx is the fitted alpha end point (vertex offset + alpha range) - delta.
  struct ProfileMatch { bool valid{false}; double delta{0}, length{0}, scale{0}; };
  ProfileMatch matchToLongestAlpha(const TrackSegment3D & aSegment) const;

  /// dE/dx fit, as in the automatic reconstruction (12C + alpha and alpha hypotheses), of a
  /// clicked 2-prong track: the profile along the line from the end of the shorter segment
  /// (carbon) through the vertex to the end of the longer one (alpha); the orientation is kept
  /// and the vertex is constrained to its clicked position. The track is not changed;
  /// getdEdx(), getdEdxHisto() and getClickeddEdx() give the fit.
  pid_type fitClickedTwoProngdEdx();

  /// automatic three-prong track (reconstruction.threeProngFit): the matches of the shorter alphas
  /// (index 1, 2) to the dE/dx fit of the longest one, as for a clicked 3-prong track; empty when
  /// the track is not a three-prong one or the dE/dx fit failed
  const std::vector<ProfileMatch> & getThreeProngMatches() const { return myThreeProngMatches; }
  /// three-prong builder with the settings of the reconstruction (e.g. for its width profiles)
  const ThreeProngBuilder & getThreeProngBuilder() const { return myThreeProngBuilder; }

  /// result of the last dE/dx fit of a clicked track (fitLongestSegmentdEdx, fitClickedTwoProngdEdx)
  struct ClickeddEdx { pid_type eventType{pid_type::UNKNOWN}; double vertexOffset{0}, alphaRange{0}, carbonRange{0}; };
  const ClickeddEdx & getClickeddEdx() const { return myClickeddEdx; }

  /// Fit of the current (clicked) multi-segment track to the rec hits: common vertex and segment
  /// directions (each hit counts for its nearest segment, truncated quadratic distance in the
  /// U/V/W projections), then the segment lengths from the charge along the fitted directions.
  /// The track is kept when the fit fails or does not improve it. Returns true when updated.
  /// backToBack (2 segments only): one common direction, the two segments opposite to each other
  /// from the vertex, as in the automatic reconstruction; the start is the line through the two
  /// clicked ends with the clicked vertex projected on it, kept when the fit does not improve it.
  bool fitClickedTrackToHits(bool backToBack=false);

private:

  void setPressure(double aPressure);

  void makeRecHits(int iDir);

  void fillHoughAccumulator(int iDir);

  TrackSegment2DCollection findSegment2DCollection(int iDir);
  
  TrackSegment2D findSegment2D(int iDir, int iPeak) const;

  /// Calculate lengths of 1D projections and store them in the map
  /// Calculate positions of maximum charge in strip-time projections and store them in the map
  void getSignedLengthsAndMaxPos(int iTrack2DSeed=-1);

  /// Calculate track segment tangent in 3D
  /// There are requirements for minimal length of 2D projection to 
  /// provide reliable estimate of the bias
  /// if guiMode is true, then the tangent is calculated from signed lengths
  /// as length from clicking have reliable orientation
  TVector3 getTangent(int iTrack2DSeed=-1, bool guiMode=false);

  /// Calculate track segment bias in 2D. Bias is defined as 
  /// position of the maximum charge in time-strip projection.
  /// if iTrack2DSeed is given, then the bias is taken from the seed
  TVector2 get2DBias(definitions::projection_type iProj, int iTrack2DSeed = -1) const;

  /// Calculate track segment bias in 3D
  /// if acceptDot==true, then bias is calculated even for very short tracks, i.e dots
  /// otherwise there are requirements for minimal length of 2D projection to 
  /// provide reliable estimate of the bias
  TVector3 getBias(int iTrack2DSeed=-1,  bool acceptDot=false);

  /// Calculate length in XY plane from two projections using formula for length 
  /// in covariant coordinates: l = sqrt(g_ij * dx^i * dx^j)
  double getXYLength(definitions::projection_type dir1, 
                     definitions::projection_type dir2) const;

  /// Calculate the 3D track azimuthal angle using ratios
  /// of the unsigned lengths of projections on strip directions
  double getTangentPhiFromUnsignedLengths() const;

  /// Solve equation for cos(phi) and sin(phi) for given two projection tangents
  /// use signed lengths.
  double getTangentPhiFromSignedLengths(definitions::projection_type dir1, 
                                        definitions::projection_type dir2) const;
  

  /// Calculate length of track projection on strip direction.
  /// Sign of the length is determined by the position of maximum:
  /// -1 -> maximum closer to the beginning
  /// +1 -> maximum closer  the end
  /// this sets tangent along the alpha track from C+alpha events
  /// Maximum is found from give 2D projection - auxProj
  /// the auxProj should be a projection with longest track
  /// if iTrack2DSeed is given, then the length is taken from the seed
  double getSignedLengthProjection(definitions::projection_type iProj,
                                   definitions::projection_type auxProj=definitions::projection_type::DIR_U,
                                   int iTrack2DSeed = -1) const;

  /// Calculate length of track projection on strip direction.
  /// use TProfile. This works only for nearly horizontal or vertical tracks
  double getLengthProjectionFromProfile(definitions::projection_type iProj, 
                                        definitions::projection_type auxProj) const;                             


  TrackSegment3D buildSegment3D(int iTrackSeed=-1, bool guiMode=false);

  /// Fit a dot - a very short cluster, 
  /// failing minimal length requirements for bias and tangent estimation
  Track3D fitDot(Track3D & aFittedTrack);

  /// Fit track restricted parameter set
  /// TANGENT - only tangent is fitted
  /// BIAS - only bias is fitted
  /// BIAS_TANGENT - both bias and tangent are fitted
  void fitTrack3DInSelectedDir(Track3D & aTrackCandidate, definitions::fit_type fitType);

  Track3D fitTrack3D(const Track3D & aTrackCandidate);

  Track3D fitEventHypothesis(const Track3D & aTrackCandidate);

  /// dE/dx fit of an automatic three-prong track as for a clicked one (fitLongestSegmentdEdx,
  /// matchToLongestAlpha); sets the dE/dx loss of the track and the diffusion of its longest
  /// segment (fit failed: fallbackLoss), the matches in myThreeProngMatches
  void fitThreeProngdEdx(Track3D & aTrack, double fallbackLoss);

  /// Result of one dE/dx fit, copied from the fitter (a second fit overwrites its state).
  struct HypothesisFit {
    pid_type eventType{pid_type::UNKNOWN};
    bool isReflected{false};
    double vertexOffset{0}, alphaRange{0}, carbonRange{0}, loss{0}, diffusion{0};
    dEdxFitter::Kinematics kinematics{dEdxFitter::Kinematics::FREE};
    pid_type recoilPID{pid_type::CARBON_12};
    TH1F fittedHisto;
  };
  HypothesisFit getHypothesisFit() const;

  /// Gains of the current run from the gain table; false if not known.
  bool getRunGains(GainTable::Entry & gains) const;

  /// R = Q/(G_raw E_dep), E_dep = T_alpha(L_alpha) + T_recoil(L_recoil) (SRIM, run pressure).
  double getChargeRatio(double charge, double gainRaw, const HypothesisFit & aFit);
  
  ROOT::Fit::FitResult fitTrackNodesBiasTangent(const Track3D & aTrack, definitions::fit_type fitType) const;

  /// Positions of the bins where the cumulative charge of the projection crosses
  /// 1% and 99% of the total, moved outwards by binMargin bins (inwards for a
  /// negative binMargin). An empty projection gives a zero length range.
  std::tuple<double, double> getProjectionEdges(const TH1D &hProj, int binMargin) const;

  std::shared_ptr<EventTPC> myEventPtr;
  std::shared_ptr<GeometryTPC> myGeometryPtr;
  RecHitBuilder myRecHitBuilder;
  ImageDeconvolver myDeconvolver;        // optional deconvolution of the clean cluster (reconstruction.deconvolution*)
  bool deconvolutionEnabled{false};
  bool isDeconvolutionResponseLoaded{false};
  std::string myDeconvolutionResponseFile; // reconstruction.deconvolutionResponseFile
  dEdxFitter mydEdxFitter;
  ChargeProfileBuilder myProfileBuilder; // track charge profile for the current track parameters
  TH1F mydEdxHisto;                      // profile of the chosen dE/dx fit (for drawing)
  double myLongestAlphaEnd{0};           // end of the alpha fitted by fitLongestSegmentdEdx (profile coordinates)
  double myLongestAlphaNorm{0};          // charge/mm per projection at the maximum of that profile (its normalisation)
  ClickeddEdx myClickeddEdx;             // last dE/dx fit of a clicked track
  std::vector<ProfileMatch> myThreeProngMatches; // shorter alphas of an automatic three-prong track matched to the longest
  double myPressure{190};
  double myTemperature{293.15};
  std::shared_ptr<const GainTable> myGainTable;   ///< null: no charge -> energy conversion, no R selection
  IonRangeCalculator myRangeCalculator;
  bool dEdxOrientationByR{false};                 ///< refit the other alpha-C orientation, keep the better R (off: on 150 events it raised the bad fits from 13% to 31%)
  double dEdxOrientationVertexWindow{6.0};        ///< [mm] vertex window of that refit
  double protonMaxChargeRatio{0.4};               ///< alpha + C with 0 < R below this: tagged as proton + 15N; 0: off
  bool threeProngFitEnabled{false};               ///< reconstruction.threeProngFit
  ThreeProngBuilder myThreeProngBuilder;          ///< three-prong fit after the two-prong fit
  
  std::vector<double> phiPitchDirection;

  bool myHistoInitialized;
  bool useMLSeed{true}, useMLConstraint{true};   ///< reconstruction.mlSeed, reconstruction.mlVertexConstraint
  int nAccumulatorRhoBins, nAccumulatorPhiBins;
  std::shared_ptr<TensorflowModel> myMLTrackBuilder;

  //  TVector3 aHoughOffest;
  std::vector<TVector3> myHoughOffset;
  std::vector<TH2D> myAccumulators;
  std::vector<TH2D> myRecHits, myRawHits;
  TH1D hTimeProjection;
  std::vector<TrackSegment2DCollection> my2DSeeds;

  TrackSegment2D dummySegment2D;
  TrackSegment3D myTrack3DSeed, dummySegment3D;  
  Track3D myFittedTrack;
  /// Track fitted by fitTrackNodesBiasTangent: the fitter FCN, and the FitResult
  /// it returns, refer to this object, so it has to outlive the call.
  mutable Track3D myFitCandidate;
  
  mutable ROOT::Fit::Fitter fitter;

  std::map<definitions::projection_type, double> lengths;
  std::map<definitions::projection_type, TVector2> biases2D;
  definitions::projection_type long_proj_type{definitions::projection_type::DIR_U};

  double minStripProjLength{20}; //parameter to be moved to configuration
  double minStripProjLengthForVertTracks{20}; //parameter to be moved to configuration
  double minTimeProjLength{20};  //parameter to be moved to configuration 
  double epsilon{1E-2};          //parameter to be moved to configuration
  int stripDiffusionMargin{-1}; //[bins], negative: projection range shrunk; parameter to be moved to configuration
  int timeDiffusionMargin{-1};  //[bins], negative: projection range shrunk; parameter to be moved to configuration
  double minTkLenghtWithHypothesis{30}; //parameter to be moved to configuration

};
#endif

