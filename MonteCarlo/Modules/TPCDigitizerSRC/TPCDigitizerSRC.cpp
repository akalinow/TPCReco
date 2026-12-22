#include "TPCDigitizerSRC.h"
#include "boost/core/null_deleter.hpp"
#include "TPCReco/ConfigManager.h"
#include "TPCReco/ResourcePath.h"
#include "TRandom.h"
#include "TH1D.h"
#include <iostream>
#include <cmath>
#include <map>
#include <vector>

namespace fs = boost::filesystem;

fwk::VModule::EResultFlag TPCDigitizerSRC::Init(boost::property_tree::ptree config) {
    // NOTE: Arithmetic BOOST ptree members are accessed via static method: ConfigManager::getScalar<double>(tree, "some.branch")
    //       instead of: tree.get<double>("some.branch")
    //       in order to enable MATH expressions in MC JSON config files (e.g. "M_PI/2")

    aEventInfo = std::make_unique<eventraw::EventInfo>();
    aEventInfo->SetPedestalSubtracted(true);
    aEventInfo->SetRunId(100);

    // MeVToChargeScale = config.get<double>("MeVToChargeScale"); // without MATH expressions
    // diffSigmaXY = config.get<double>("sigmaXY"); // without MATH expressions
    // diffSigmaZ = config.get<double>("sigmaZ"); // without MATH expressions
    // th2PolyPartitionX = config.get<int>("th2PolyPartitionX"); // without MATH expressions
    // th2PolyPartitionY = config.get<int>("th2PolyPartitionY"); // without MATH expressions
    // peakingTime = config.get<int>("peakingTime"); // without MATH expressions
    // nStrips = config.get<int>("nStrips"); // without MATH expressions
    // nCells = config.get<int>("nCells"); // without MATH expressions
    // nPads = config.get<int>("nPads"); // without MATH expressions
    pathToResponses = config.get<fs::path>("StripResponsePath"); // without MATH expressions
    MeVToChargeScale = ConfigManager::getScalar<double>(config, "MeVToChargeScale"); // [ADC counts/MeV]
    diffSigmaXY = ConfigManager::getScalar<double>(config, "sigmaXY"); // [mm]
    diffSigmaZ = ConfigManager::getScalar<double>(config, "sigmaZ"); // [mm]
    th2PolyPartitionX = ConfigManager::getScalar<int>(config, "th2PolyPartitionX");
    th2PolyPartitionY = ConfigManager::getScalar<int>(config, "th2PolyPartitionY");
    peakingTime = ConfigManager::getScalar<int>(config, "peakingTime"); // [ns]
    nStrips = ConfigManager::getScalar<int>(config, "nStrips"); // strip response model: +/- # of neighbour strips
    nCells = ConfigManager::getScalar<int>(config, "nCells"); // strip response model: +/- # of neighbour time cells
    nPads = ConfigManager::getScalar<double>(config, "nPads"); // strip response model: +/- # of neighbour diamond-shaped pads along the strip

    geometry->SetTH2PolyPartition(th2PolyPartitionX,th2PolyPartitionY);

    auto fname = StripResponseCalculator::generateRootFileName(nStrips, nCells, nPads, diffSigmaXY, diffSigmaZ,
                                                               peakingTime, geometry->GetSamplingRate(),
                                                               geometry->GetDriftVelocity());
    auto filePath = pathToResponses / fname;
    if (fs::exists(filePath)) {
        calculator = std::make_unique<StripResponseCalculator>(geometry, nStrips, nCells, nPads, diffSigmaXY,
                                                               diffSigmaZ, peakingTime, filePath.c_str());
    } else {
        std::stringstream msg;
        msg << "File " << filePath
                  << " does not exist! Please make sure a ROOT file with strip responses is present in given directory!"
                  << std::endl;
        throw std::runtime_error(msg.str());
    }
    enableSimHitsPerTrack = config.get<bool>("transient.enableSimHitsPerTrack"); // enabled when Track3DBuilder MC module is present
    driftDiffusionT = config.get_optional<std::string>("driftDiffusionT") ? ConfigManager::getScalar<double>(config, "driftDiffusionT") : 0.0;
    driftDiffusionL = config.get_optional<std::string>("driftDiffusionL") ? ConfigManager::getScalar<double>(config, "driftDiffusionL") : 0.0;
    driftGEMZ = config.get_optional<std::string>("driftGEMZ") ? ConfigManager::getScalar<double>(config, "driftGEMZ") : geometry->GetDriftCageZmin();
    if(config.get_optional<std::string>("driftZRef")) throw std::runtime_error("TPCDigitizerSRC: driftZRef is obsolete, the drift distance is taken from the GEM plane (driftGEMZ)");
    driftSubCharges = config.get_optional<std::string>("driftSubCharges") ? ConfigManager::getScalar<int>(config, "driftSubCharges") : 10;
    if(driftDiffusionT<0 || driftDiffusionL<0 || driftSubCharges<1) throw std::runtime_error("TPCDigitizerSRC: invalid drift diffusion settings");
    auto optional = [&config](const std::string &key) {
        return config.get_optional<std::string>(key) ? ConfigManager::getScalar<double>(config, key) : 0.0;
    };
    // electron attachment was removed (22 Dec 2026: not supported by the event charge of the HIgS 2022 data); refuse
    // configurations that still ask for it instead of silently ignoring it
    if(optional("driftAttachment") != 0) throw std::runtime_error("TPCDigitizerSRC: driftAttachment is no longer supported (removed 22 Dec 2026); set it to 0 or remove it");
    haloFractionT = optional("haloFractionT"); haloSigmaT = optional("haloSigmaT");
    haloFractionL = optional("haloFractionL"); haloSigmaL = optional("haloSigmaL");
    if(haloFractionT<0 || haloFractionT>1 || haloFractionL<0 || haloFractionL>1 || haloSigmaT<0 || haloSigmaL<0)
        throw std::runtime_error("TPCDigitizerSRC: invalid halo settings");
    timeTailFraction = optional("timeTailFraction");
    timeTailTau = optional("timeTailTau");
    if(timeTailFraction<0 || timeTailFraction>1 || timeTailTau<0 || (timeTailFraction>0 && timeTailTau==0))
        throw std::runtime_error("TPCDigitizerSRC: invalid time tail settings (timeTailFraction in [0,1], timeTailTau > 0 [ns])");
    tailKernel.clear();
    if(timeTailFraction>0){
        const double cellNs = 1000.0 / geometry->GetSamplingRate(); // [ns]
        const int nCellsTail = geometry->GetAgetNtimecells();
        double sum = 0;
        for(int i = 0; i < nCellsTail; i++){
            const double v = std::exp(-i * cellNs / timeTailTau);
            if(v < 1e-6) break;
            tailKernel.push_back(v); sum += v;
        }
        for(auto &v : tailKernel) v /= sum;
    }
    gainMap.reset();
    const std::string gainMapFile = config.get<std::string>("gainMapFile", "");
    if(!gainMapFile.empty()){
        gainMap = std::make_unique<GainMap>(ResourcePath::resolve(gainMapFile));
        std::cout << "TPCDigitizerSRC: gain map " << gainMap->getFileName() << ", g(-150) = " << gainMap->getGain(-150)
                  << ", g(0) = " << gainMap->getGain(0) << ", g(150) = " << gainMap->getGain(150) << std::endl;
    }
    eventGainSmear = optional("eventGainSmear");
    if(eventGainSmear < 0) throw std::runtime_error("TPCDigitizerSRC: eventGainSmear must be >= 0");
    if(eventGainSmear > 0) std::cout << "TPCDigitizerSRC: event gain fluctuation, relative sigma " << eventGainSmear << std::endl;
    adcPoissonSmear = config.get_optional<bool>("adcPoissonSmear").value_or(false);
    adcSmearScale = config.get_optional<std::string>("adcSmearScale") ? ConfigManager::getScalar<double>(config, "adcSmearScale") : 1.0;
    if(!(adcSmearScale > 0)) throw std::runtime_error("TPCDigitizerSRC: adcSmearScale must be > 0");
    if(adcPoissonSmear) std::cout << "TPCDigitizerSRC: Poisson-like ADC spread, variance " << adcSmearScale << " x ADC" << std::endl;
    subtractResponseDelay = config.get_optional<bool>("subtractResponseDelay").value_or(false);
    responseDelayMM = 0;
    if(subtractResponseDelay){
        // mean of the time kernel: response per relative time cell averaged over the charge position within the cell
        double sum = 0, sumD = 0;
        for(int d = -calculator->getDeltaTimecells(); d <= calculator->getDeltaTimecells(); d++){
            auto h = calculator->getTimeResponseHistogram(d);
            if(!h || h->GetNbinsX() < 1) continue;
            const double v = h->Integral() / h->GetNbinsX();
            sum += v; sumD += d * v;
        }
        if(!(sum > 0)) throw std::runtime_error("TPCDigitizerSRC: subtractResponseDelay: no time response in the strip response file");
        responseDelayMM = sumD / sum * geometry->GetTimeBinWidth();
        std::cout << "TPCDigitizerSRC: mean delay of the time response " << sumD / sum << " time cells = "
                  << responseDelayMM << " mm, subtracted from Z_DET of the deposits" << std::endl;
    }
    return fwk::VModule::eSuccess;
}

fwk::VModule::EResultFlag TPCDigitizerSRC::Process(ModuleExchangeSpace &event) {
    aEventInfo->SetEventId(eventID++);
    auto &currentSimEvent = event.simEvt;
    auto null_deleter = [](PEventTPC*) {};
    currentPEventTPC = std::shared_ptr<PEventTPC>(&event.tpcPEvt, null_deleter);
    currentPEventTPC->Clear();

    // used by Track3DBuilder to store true RecHits per individual generator level TrackSegment3D
    auto iTrack=0U; // track iterator for event.trackPEvt[] vector
    if(enableSimHitsPerTrack) {
      event.trackPEvt.resize(currentSimEvent.GetTracks().size());
    }

    // event-level gain factor (1 when off; no random number drawn then, so the events are unchanged for a given seed)
    double eventGain = 1.0;
    if(eventGainSmear > 0) do { eventGain = gRandom->Gaus(1.0, eventGainSmear); } while(eventGain <= 0);

    // z shift applied by TriggerSimulator (0 without it): z_true = z - triggerShiftZ
    const double triggerShiftZ = currentSimEvent.GetTrigShiftedVertexPosition().Z() - currentSimEvent.GetTrueVertexPosition().Z();

    // Loop over tracks
    for (auto &t: currentSimEvent.GetTracks()) {
        iTrack++;
        // used by Track3DBuilder to store true RecHits per individual generator level TrackSegment3D
        auto trackPEventTPC = std::shared_ptr<PEventTPC>((enableSimHitsPerTrack ? &event.trackPEvt.at(iTrack-1) : nullptr), null_deleter);
        if(enableSimHitsPerTrack) {
	  trackPEventTPC->Clear();
	}

        // Loop over hits
        for (auto &h: t.GetHits()) {
            auto pos = h.GetPosition();
            auto edep = h.GetEnergy();
            auto isIn = geometry->IsInsideActiveVolume(pos);
            h.SetInside(isIn);
            if (isIn) {
	      const double drift = std::max(0.0, pos.Z() - triggerShiftZ - driftGEMZ) / 10.0; // [cm] physical drift distance
	      const double sT = driftDiffusionT * std::sqrt(drift), sL = driftDiffusionL * std::sqrt(drift);
	      const bool haloT = haloFractionT > 0 && haloSigmaT > 0, haloL = haloFractionL > 0 && haloSigmaL > 0;
	      // event gain factor and the relative gain at X_DET (1 without a gain map)
	      const double survive = eventGain * (gainMap ? gainMap->getGain(pos.X()) : 1.0);
	      if (sT > 0 || sL > 0 || haloT || haloL) {
		const double q = survive * edep * MeVToChargeScale / driftSubCharges;
		const double hT = std::sqrt(sT * sT + haloSigmaT * haloSigmaT), hL = std::sqrt(sL * sL + haloSigmaL * haloSigmaL);
		for (int i = 0; i < driftSubCharges; i++) {
		  // halo: no random numbers drawn when disabled (same events as before for a given seed)
		  const double wL = (haloL && gRandom->Uniform() < haloFractionL) ? hL : sL;
		  const double wT = (haloT && gRandom->Uniform() < haloFractionT) ? hT : sT;
		  TVector3 p(gRandom->Gaus(pos.X(), wT), gRandom->Gaus(pos.Y(), wT), gRandom->Gaus(pos.Z() - responseDelayMM, wL));
		  calculator->addCharge(p, q, currentPEventTPC);
		  if(enableSimHitsPerTrack) calculator->addCharge(p, q, trackPEventTPC);
		}
	      } else {
		const TVector3 p(pos.X(), pos.Y(), pos.Z() - responseDelayMM);
		calculator->addCharge(p, survive * edep * MeVToChargeScale, currentPEventTPC);
		// used by Track3DBuilder to store true RecHits per individual generator level TrackSegment3D
		if(enableSimHitsPerTrack) calculator->addCharge(p, survive * edep * MeVToChargeScale, trackPEventTPC);
	      }
	    }
        }
    }
    if(!tailKernel.empty()){
        applyTimeTail(*currentPEventTPC);
        if(enableSimHitsPerTrack) for(auto &tp : event.trackPEvt) applyTimeTail(tp);
    }
    if(adcPoissonSmear) applyAdcSmear(*currentPEventTPC);
    currentPEventTPC->SetEventInfo(*aEventInfo);
    event.eventInfo = *aEventInfo;
    return fwk::VModule::eSuccess;
}

void TPCDigitizerSRC::applyTimeTail(PEventTPC &aEvent) const {
    // waveforms per channel from the charge map, then add (q * e - q) * timeTailFraction
    const int nCellsMax = geometry->GetAgetNtimecells();
    std::map<std::tuple<int, int, int>, std::vector<double>> waveforms;
    for(const auto &it : aEvent.GetChargeMap()){
        const int cell = std::get<3>(it.first);
        if(cell < 0 || cell >= nCellsMax || it.second == 0) continue;
        auto &w = waveforms[std::make_tuple(std::get<0>(it.first), std::get<1>(it.first), std::get<2>(it.first))];
        if(w.empty()) w.assign(nCellsMax, 0.0);
        w[cell] += it.second;
    }
    const int K = static_cast<int>(tailKernel.size());
    std::vector<double> delta(nCellsMax);
    for(const auto &it : waveforms){
        const auto &q = it.second;
        std::fill(delta.begin(), delta.end(), 0.0);
        for(int c = 0; c < nCellsMax; c++){
            if(q[c] == 0) continue;
            const double a = timeTailFraction * q[c];
            delta[c] -= a;
            for(int j = 0; j < K && c + j < nCellsMax; j++) delta[c + j] += a * tailKernel[j];
        }
        auto strip = geometry->GetStripByDir(std::get<0>(it.first), std::get<1>(it.first), std::get<2>(it.first));
        if(!strip) continue;
        for(int c = 0; c < nCellsMax; c++) if(delta[c] != 0) aEvent.AddValByStrip(strip, c, delta[c]);
    }
}

void TPCDigitizerSRC::applyAdcSmear(PEventTPC &aEvent) const {
    // copy the cells first: AddValByStrip modifies the map
    std::vector<std::pair<std::tuple<int, int, int, int>, double>> cells(aEvent.GetChargeMap().begin(), aEvent.GetChargeMap().end());
    for(const auto &it : cells){
        const double v = it.second;
        if(!(v > 0)) continue;
        const double n = v / adcSmearScale; // number of "quanta"
        const double smeared = n > 20 ? gRandom->Gaus(v, std::sqrt(adcSmearScale * v)) : adcSmearScale * gRandom->Poisson(n);
        auto strip = geometry->GetStripByDir(std::get<0>(it.first), std::get<1>(it.first), std::get<2>(it.first));
        if(!strip) continue;
        aEvent.AddValByStrip(strip, std::get<3>(it.first), smeared - v);
    }
}

fwk::VModule::EResultFlag TPCDigitizerSRC::Finish() {
    return fwk::VModule::eSuccess;
}
