#ifndef TPCSOFT_TPCNOISEGENERATOR_H
#define TPCSOFT_TPCNOISEGENERATOR_H

#include "TPCReco/VModule.h"
#include "TPCReco/GeometryTPC.h"
#include <vector>

// Electronic noise of the readout, added to the digitized event (run after the digitizer, e.g. TPCDigitizerSRC).
// For every channel (strip) of the geometry and every time cell of [minSignalCell, maxSignalCell]:
//   noise(cell) = offset + sum_{k=-K..K} noiseKernel[|k|] * w(cell + k),
// w ~ N(0, 1) independent per channel and cell, offset ~ N(0, noiseOffsetSigma) constant per channel and event.
// The kernel (symmetric FIR filter, K = size - 1) sets the time correlation and, with the offset, the variance:
// sigma^2 = noiseOffsetSigma^2 + sum_k noiseKernel[|k|]^2 [ADC^2]. Data (HIgS 2022, 4 Dec 2026): pedestal-subtracted
// noise away from the tracks, Gaussian, sigma = 7.1 ADC, of which an event-constant offset of 2.9 ADC (the residual of
// the per-event pedestal), and band-limited (correlation 0.88 / 0.56 / 0.0 at 1 / 3 / 10 cells);
// kernel from the measured autocovariance (WarsawTPC_Claude/data/HIgS_2022_noise/derive_kernel.py).
// Optional noiseScaleUVW: three factors multiplying the noise (offset and filtered part) of the U, V and W channels
// (default 1 1 1; data: the U strips are noisier by ~6 %).
// Optional noiseCommonSigma: a component common to all channels of one direction and section, per cell, with the
// same kernel (default 0).
// The noise is added to the event only (event.tpcPEvt), not to the true hits per track (event.trackPEvt).
class TPCNoiseGenerator : public fwk::VModule {
public:
    EResultFlag Init(boost::property_tree::ptree config) override;

    EResultFlag Process(ModuleExchangeSpace &event) override;

    EResultFlag Finish() override;

private:
    void filteredNoise(std::vector<double> &out);   // kernel-filtered unit white noise, one value per signal cell

    std::vector<double> kernel;        // noiseKernel[0..K]
    double offsetSigma{0};             // [ADC]
    double commonSigma{0};             // [ADC] scale of the common component (kernel normalised to unit variance)
    int minCell{5}, maxCell{506};      // signal window (as EventSourceGRAW: pedestal.minSignalCell, maxSignalCell)
    std::vector<double> white, buffer;
    std::vector<std::shared_ptr<StripTPC>> strips;
    std::vector<int> stripGroup;       // index of the (direction, section) group of every strip
    std::vector<double> stripScale;    // noiseScaleUVW of the direction of every strip
    double scaleUVW[3]{1, 1, 1};
    int nGroups{0};

    REGISTER_MODULE(TPCNoiseGenerator)
};


#endif //TPCSOFT_TPCNOISEGENERATOR_H
