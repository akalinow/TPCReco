#ifndef TPCSOFT_TRIGGERSIMULATOR_H
#define TPCSOFT_TRIGGERSIMULATOR_H

#include "TPCReco/VModule.h"
#include "TPCReco/GeometryTPC.h"
#include <vector>

/// Self-trigger of the TPC: the event is shifted along Z_DET so that the trigger time is at TriggerArrival
/// (fraction of the time window).
/// Default (TriggerThreshold = 0): the trigger time is the arrival of the first energy deposit inside the active volume.
/// With TriggerThreshold > 0 (MeV): the trigger of the HIgS 2022 data is modelled (M. Fila, PhD thesis, sec. 2.5: last-GEM
/// signal, preamplifier, fast filter amplifier with 100 ns integration and 500 ns differentiation, discriminator): the
/// energy of the deposits, arriving at the readout plane at t = (z - z_first) / v_drift, is folded with the CR-RC shape
/// exp(-t/TriggerShapingDecay) - exp(-t/TriggerShapingRise), normalised to a peak of 1 (a point deposit E gives a peak
/// of E MeV); the trigger is the first crossing of TriggerThreshold, plus an optional Gaussian TriggerJitter [ns].
/// A track whose charge arrives over a long time (steep tracks) triggers later than one whose charge arrives at once.
/// Events that never cross the threshold are triggered at the maximum of the shaped signal (counted, see Finish).
class TriggerSimulator : public fwk::VModule{
public:
    EResultFlag Init(boost::property_tree::ptree config) override;

    EResultFlag Process(ModuleExchangeSpace &event) override;

    EResultFlag Finish() override;
private:
    double findMinZ(SimEvent& ev);
    /// shaped signal of the deposits of the event (time bins of timeStep from the first deposit) and the deposits' minimum z
    std::vector<double> shapedSignal(SimEvent& ev, double &zFirst) const;
    /// first crossing of thr in the shaped signal [ns from the first deposit]; time of the maximum if never crossed
    double crossingTime(const std::vector<double> &s, double thr, bool &crossed) const;

    double triggerArrival{};
    double getZmin{}, getZmax{};
    double threshold{0};      // [MeV] 0: trigger on the first deposit
    double tauRise{100};      // [ns]
    double tauDecay{500};     // [ns]
    double jitter{0};         // [ns]
    double timeStep{10};      // [ns]
    double vDrift{1};         // [mm/ns]
    std::vector<double> shape;            // CR-RC shape per time step, peak 1
    std::vector<double> debugThresholds;  // [MeV] print the crossing times of these thresholds per event
    unsigned long nEvents{0}, nNotCrossed{0};

REGISTER_MODULE(TriggerSimulator)
};


#endif //TPCSOFT_TRIGGERSIMULATOR_H
