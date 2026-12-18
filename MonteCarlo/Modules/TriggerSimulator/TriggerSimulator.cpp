#include "TriggerSimulator.h"
#include "TPCReco/ConfigManager.h"
#include "TRandom.h"
#include <algorithm>
#include <cmath>
#include <iostream>

fwk::VModule::EResultFlag TriggerSimulator::Init(boost::property_tree::ptree config) {
    // NOTE: Arithmetic BOOST ptree members are accessed via static method: ConfigManager::getScalar<double>(tree, "some.branch")
    //       instead of: tree.get<double>("some.branch")
    //       in order to enable MATH expressions in MC JSON config files (e.g. "M_PI/2")

    // triggerArrival = ConfigManager::getScalar<double>(config, "TriggerArrival"); // without MATH expressionss
    triggerArrival = ConfigManager::getScalar<double>(config, "TriggerArrival"); // range [0,1]
    auto err=false;
    getZmin = geometry->Timecell2pos(0,err);
    getZmax = geometry->Timecell2pos(geometry->GetAgetNtimecells()-1,err);

    auto optional = [&config](const std::string &key, double def) {
        return config.get_optional<std::string>(key) ? ConfigManager::getScalar<double>(config, key) : def;
    };
    threshold = optional("TriggerThreshold", 0.0);
    tauRise = optional("TriggerShapingRise", 100.0);
    tauDecay = optional("TriggerShapingDecay", 500.0);
    jitter = optional("TriggerJitter", 0.0);
    timeStep = optional("TriggerTimeStep", 10.0);
    if(threshold < 0 || jitter < 0 || tauRise <= 0 || tauDecay <= tauRise || timeStep <= 0)
        throw std::runtime_error("TriggerSimulator: invalid trigger settings (TriggerThreshold >= 0, TriggerJitter >= 0, "
                                 "0 < TriggerShapingRise < TriggerShapingDecay, TriggerTimeStep > 0)");
    debugThresholds.clear();
    if(auto list = config.get_child_optional("TriggerDebugThresholds"))
        for(const auto &it : *list) debugThresholds.push_back(it.second.get_value<double>());
    vDrift = geometry->GetDriftVelocity() * 0.01; // [cm/us] -> [mm/ns]
    // CR-RC shape, normalised to a peak of 1
    shape.clear();
    for(double t = 0; t < 8 * tauDecay; t += timeStep) shape.push_back(std::exp(-t / tauDecay) - std::exp(-t / tauRise));
    const double peak = *std::max_element(shape.begin(), shape.end());
    for(auto &v : shape) v /= peak;
    if(threshold > 0)
        std::cout << "TriggerSimulator: threshold " << threshold << " MeV on the CR-RC (" << tauRise << " / " << tauDecay
                  << " ns) shaped deposit signal, jitter " << jitter << " ns, drift velocity " << vDrift << " mm/ns" << std::endl;
    return eSuccess;
}

std::vector<double> TriggerSimulator::shapedSignal(SimEvent &ev, double &zFirst) const {
    std::vector<std::pair<double, double>> deposits; // (z, energy)
    for(auto &t : ev.GetTracks())
        for(const auto &h : t.GetHits())
            if(geometry->IsInsideActiveVolume(h.GetPosition())) deposits.emplace_back(h.GetPosition().Z(), h.GetEnergy());
    if(deposits.empty()) { zFirst = 0; return {}; }
    zFirst = std::min_element(deposits.begin(), deposits.end())->first;
    double zLast = std::max_element(deposits.begin(), deposits.end())->first;
    const size_t nArr = static_cast<size_t>((zLast - zFirst) / vDrift / timeStep) + 1;
    std::vector<double> arrival(nArr, 0.0);
    for(const auto &d : deposits) arrival[static_cast<size_t>((d.first - zFirst) / vDrift / timeStep)] += d.second;
    std::vector<double> s(nArr + shape.size(), 0.0);
    for(size_t i = 0; i < nArr; i++) {
        if(arrival[i] == 0) continue;
        for(size_t j = 0; j < shape.size(); j++) s[i + j] += arrival[i] * shape[j];
    }
    return s;
}

double TriggerSimulator::crossingTime(const std::vector<double> &s, double thr, bool &crossed) const {
    crossed = false;
    if(s.empty()) return 0;
    for(size_t i = 0; i < s.size(); i++)
        if(s[i] >= thr) {
            crossed = true;
            if(i == 0) return 0;
            return timeStep * (i - 1 + (thr - s[i - 1]) / (s[i] - s[i - 1])); // linear interpolation
        }
    return timeStep * (std::max_element(s.begin(), s.end()) - s.begin());
}

fwk::VModule::EResultFlag TriggerSimulator::Process(ModuleExchangeSpace &event) {
    auto& currentSimEv = event.simEvt;
    auto minZFromTrack = findMinZ(currentSimEv);
    double zTrigger = minZFromTrack;
    nEvents++;
    if(threshold > 0 || !debugThresholds.empty()) {
        double zFirst = 0;
        const auto s = shapedSignal(currentSimEv, zFirst);
        if(threshold > 0 && !s.empty()) {
            bool crossed = false;
            double t = crossingTime(s, threshold, crossed);
            if(!crossed) nNotCrossed++;
            if(jitter > 0) t += gRandom->Gaus(0, jitter);
            zTrigger = zFirst + vDrift * t;
        }
        if(!debugThresholds.empty()) {
            // direction of the longest track (first -> last hit), for calibration
            double cosTheta = 0, len = -1;
            for(auto &t : currentSimEv.GetTracks()) {
                const auto &hits = t.GetHits();
                if(hits.size() < 2) continue;
                const auto d = hits.back().GetPosition() - hits.front().GetPosition();
                if(d.Mag() > len) { len = d.Mag(); cosTheta = d.Z() / d.Mag(); }
            }
            std::cout << "TriggerSimulatorDebug event " << nEvents - 1 << " cosTheta " << cosTheta << " length " << len
                      << " zFirst " << zFirst << " Emax " << (s.empty() ? 0 : *std::max_element(s.begin(), s.end())) << " t";
            for(auto thr : debugThresholds) {
                bool crossed = false;
                const double t = crossingTime(s, thr, crossed);
                std::cout << " " << (crossed ? t : -1);
            }
            std::cout << std::endl;
        }
    }
    auto zOffset = -zTrigger + getZmin + triggerArrival * (getZmax - getZmin);
    TVector3 offset{0,0,zOffset};
    currentSimEv.Shift(offset);
    return eSuccess;
}

fwk::VModule::EResultFlag TriggerSimulator::Finish() {
    if(threshold > 0)
        std::cout << "TriggerSimulator: " << nNotCrossed << " of " << nEvents
                  << " events below the trigger threshold (triggered at the maximum of the shaped signal)" << std::endl;
    return eSuccess;
}

//take into account only points in active area
double TriggerSimulator::findMinZ(SimEvent &ev) {
    std::vector<double> zPoints;
    for(auto& t: ev.GetTracks() ){
        bool trackInside = false;
        for(const auto& h: t.GetHits()){
            auto pos = h.GetPosition();
            if(geometry->IsInsideActiveVolume(pos)) {
                zPoints.push_back(pos.Z());
                trackInside =true;
            }
        }
        t.SetOutOfActiveVolume(!trackInside);
    }
    //if there are no energy deposits inside the active volume we return zero here
    if(zPoints.empty())
        return 0;
    return *std::min_element(zPoints.begin(), zPoints.end());
}
