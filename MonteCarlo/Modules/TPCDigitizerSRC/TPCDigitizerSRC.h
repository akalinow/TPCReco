#ifndef TPCSOFT_TPCDIGITIZERSRC_H
#define TPCSOFT_TPCDIGITIZERSRC_H

#include "TPCReco/VModule.h"
#include "TPCReco/GeometryTPC.h"
#include "TPCReco/EventInfo.h"
#include "TPCReco/StripResponseCalculator.h"
#include "TPCReco/GainMap.h"
#include "boost/filesystem.hpp"


class TPCDigitizerSRC : public fwk::VModule {
public:
    EResultFlag Init(boost::property_tree::ptree config) override;

    EResultFlag Process(ModuleExchangeSpace &event) override;

    EResultFlag Finish() override;

private:
    std::unique_ptr<eventraw::EventInfo> aEventInfo;
    std::unique_ptr<StripResponseCalculator> calculator;
    std::shared_ptr<PEventTPC> currentPEventTPC;

    uint32_t eventID{};
    double MeVToChargeScale{1};
    double diffSigmaXY{};
    double diffSigmaZ{};
    int th2PolyPartitionX{};
    int th2PolyPartitionY{};
    double peakingTime{};
    int nStrips{};
    int nCells{};
    int nPads{};
    boost::filesystem::path pathToResponses;
    bool enableSimHitsPerTrack{}; // used by Track3DBuilder to create true RecHits per individual generator level TrackSegment3D
    // optional drift-dependent diffusion on top of the strip response (default off): every hit is split into
    // driftSubCharges sub-charges, each displaced by a Gaussian of variance D^2 * d [D in mm/sqrt(cm), d in cm], where
    // d is the physical drift distance from the GEM plane: d = z_true - driftGEMZ, z_true = hit z before the
    // TriggerSimulator shift (the shift is recovered per event from the true and trigger-shifted vertex). The strip
    // response (sigmaXY, sigmaZ) is then the non-diffusion part: sigma^2(d) = sigma_resp^2 + D^2 * d.
    double driftDiffusionT{0}; // [mm/sqrt(cm)] transverse (X, Y)
    double driftDiffusionL{0}; // [mm/sqrt(cm)] longitudinal (Z)
    double driftGEMZ{0};       // [mm] z_true of the GEM plane, default: geometry drift cage Zmin (closest to the readout)
    int driftSubCharges{10};
    // optional halo (default off): each sub-charge is, with probability haloFractionT (haloFractionL), displaced in
    // addition by a Gaussian of haloSigmaT (haloSigmaL) [mm] in X and Y (in Z), independent of the drift distance.
    // Describes the wide component of the measured charge profiles (about 7-8 % of the charge, total width ~2.2 mm
    // at 190 and 250 mbar, 3 Dec 2026), not explained by diffusion.
    double haloFractionT{0}, haloSigmaT{0};
    double haloFractionL{0}, haloSigmaL{0};
    // optional slow tail of the strip time response (default off): after all charges of the event are added, every
    // channel waveform q(t) becomes (1 - timeTailFraction) q(t) + timeTailFraction (q * e)(t), with e(t) the causal
    // exponential exp(-t/timeTailTau) normalised to unit sum over the time cells. The fast part (AGET shape with
    // peakingTime) is in the strip response file. Measured on the HIgS 2022 data (WarsawTPC_Claude/code/11_crosstalk.ipynb,
    // 17 Dec 2026): 5.6-7.3 % of the charge, 3.2-4.7 us. Values per working point: "timeResponse" block of the run JSONs.
    double timeTailFraction{0};
    double timeTailTau{0};     // [ns]
    std::vector<double> tailKernel; // per time cell, unit sum
    void applyTimeTail(PEventTPC &aEvent) const;
    // optional (default off): subtract the mean electronics delay of the strip response from the Z_DET of every deposit
    // (only where the charge is put; the physical drift distance for diffusion is unchanged). The
    // TriggerSimulator places the first energy deposit at TriggerArrival of the window, but the signal appears later by
    // the delay of the time response (mean of the time kernel of the response file: 7.75 cells for 232 ns, 11.6 /
    // 13.7 cells for 347 / 409 ns at 25 MHz); in the data the trigger fires on the signal. With this option the first
    // signal is at TriggerArrival, as in the data (HIgS 2022 flat tracks: first-arrival z of the MC 1.4-3.4 mm late
    // without it, 18 Dec 2026). The tail (timeTailFraction) is not included in the delay.
    bool subtractResponseDelay{false};
    // optional relative gain map of the readout plane vs X_DET (default off; file format of GainMap.h, e.g.
    // gainMap_HIgS2022_xDET.dat): the charge of every deposit is multiplied by g(X_DET) at the deposit position, the
    // inverse of the correction applied in the data reconstruction (input.gainMapFile). The map has <g> = 1 weighted
    // by the deposited energy, so MeVToChargeScale keeps its meaning. HIgS 2022 (map v2, 10 mm bins, 22 Dec 2026):
    // 0.91-0.97 at |X_DET| >= 130 mm, 1.00-1.045 in the middle, 0.986 in the central bin [-5, 5] mm.
    std::unique_ptr<GainMap> gainMap;
    double responseDelayMM{0}; // [mm] mean delay of the time kernel
    // optional Poisson-like spread of the ADC values (default off): after all charges of the event (and the time tail)
    // are added, every cell value v > 0 is replaced by a Gaussian of mean v and sigma sqrt(adcSmearScale * v) if
    // v / adcSmearScale > 20, otherwise by adcSmearScale * Poisson(v / adcSmearScale). adcSmearScale = 1: Poisson in ADC
    // counts. Applied before the noise (TPCNoiseGenerator) and not to the per-track charge maps (enableSimHitsPerTrack).
    bool adcPoissonSmear{false};
    double adcSmearScale{1}; // [ADC counts] variance per ADC count
    void applyAdcSmear(PEventTPC &aEvent) const;
    // optional event-level gain fluctuation (default off): the charge of all deposits of an event is multiplied by one
    // factor drawn per event from a Gaussian of mean 1 and sigma eventGainSmear (redrawn if <= 0). Describes the extra
    // event-to-event spread of the measured charge at fixed deposited energy (HIgS 2022 data vs MC, 22 Dec 2026: 0.042
    // at 190 mbar and 0.037 at 250 mbar; uncorrelated with the range energy, time, vertex position and orientation).
    double eventGainSmear{0};

    REGISTER_MODULE(TPCDigitizerSRC)
};


#endif //TPCSOFT_TPCDIGITIZERSRC_H
