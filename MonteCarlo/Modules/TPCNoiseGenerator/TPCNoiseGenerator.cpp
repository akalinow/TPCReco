#include "TPCNoiseGenerator.h"
#include "TPCReco/ConfigManager.h"
#include "TRandom.h"
#include <cmath>
#include <stdexcept>

fwk::VModule::EResultFlag TPCNoiseGenerator::Init(boost::property_tree::ptree config) {
    kernel.clear();
    auto k = config.get_child_optional("noiseKernel");
    if(!k || k->empty()) throw std::runtime_error("TPCNoiseGenerator: noiseKernel (list of FIR taps [ADC]) is required");
    for(const auto &item : *k) kernel.push_back(item.second.get_value<double>());
    auto optional = [&config](const std::string &key, double def) {
        return config.get_optional<std::string>(key) ? ConfigManager::getScalar<double>(config, key) : def;
    };
    offsetSigma = optional("noiseOffsetSigma", 0.0);
    commonSigma = optional("noiseCommonSigma", 0.0);
    minCell = static_cast<int>(optional("minSignalCell", 5));
    maxCell = static_cast<int>(optional("maxSignalCell", 506));
    if(auto s = config.get_child_optional("noiseScaleUVW")) {
        if(s->size() != 3) throw std::runtime_error("TPCNoiseGenerator: noiseScaleUVW needs three values (U, V, W)");
        int i = 0;
        for(const auto &item : *s) scaleUVW[i++] = item.second.get_value<double>();
    }
    if(scaleUVW[0] < 0 || scaleUVW[1] < 0 || scaleUVW[2] < 0) throw std::runtime_error("TPCNoiseGenerator: negative noiseScaleUVW");
    if(offsetSigma < 0 || commonSigma < 0) throw std::runtime_error("TPCNoiseGenerator: negative noise sigma");
    minCell = std::max(minCell, 0);
    maxCell = std::min(maxCell, geometry->GetAgetNtimecells() - 1);
    if(maxCell < minCell) throw std::runtime_error("TPCNoiseGenerator: empty signal window");

    // all channels of the geometry, grouped by direction and section
    strips.clear(); stripGroup.clear(); stripScale.clear(); nGroups = 0;
    for(int dir = 0; dir < 3; dir++) {
        for(int section : geometry->GetDirSectionIndexList(dir)) {
            for(int num = geometry->GetDirMinStrip(dir, section); num <= geometry->GetDirMaxStrip(dir, section); num++) {
                auto strip = geometry->GetStripByDir(dir, section, num);
                if(!strip) continue;
                strips.push_back(strip); stripGroup.push_back(nGroups); stripScale.push_back(scaleUVW[dir]);
            }
            nGroups++;
        }
    }
    if(strips.empty()) throw std::runtime_error("TPCNoiseGenerator: no strips in the geometry");
    return fwk::VModule::eSuccess;
}

void TPCNoiseGenerator::filteredNoise(std::vector<double> &out) {
    const int K = static_cast<int>(kernel.size()) - 1, n = maxCell - minCell + 1;
    white.resize(n + 2 * K);
    for(auto &w : white) w = gRandom->Gaus(0, 1);
    out.assign(n, 0.0);
    for(int i = 0; i < n; i++) {
        const double *w = &white[i + K];
        double s = kernel[0] * w[0];
        for(int j = 1; j <= K; j++) s += kernel[j] * (w[j] + w[-j]);
        out[i] = s;
    }
}

fwk::VModule::EResultFlag TPCNoiseGenerator::Process(ModuleExchangeSpace &event) {
    auto &pEvent = event.tpcPEvt;
    // common component per (direction, section) group, kernel normalised to unit variance
    std::vector<std::vector<double>> common;
    if(commonSigma > 0) {
        double norm = kernel[0] * kernel[0];
        for(size_t j = 1; j < kernel.size(); j++) norm += 2 * kernel[j] * kernel[j];
        const double scale = commonSigma / std::sqrt(norm);
        common.resize(nGroups);
        for(auto &c : common) { filteredNoise(c); for(auto &x : c) x *= scale; }
    }
    for(size_t i = 0; i < strips.size(); i++) {
        filteredNoise(buffer);
        const double offset = offsetSigma > 0 ? gRandom->Gaus(0, offsetSigma) : 0.0;
        for(int cell = minCell; cell <= maxCell; cell++) {
            double v = offset + buffer[cell - minCell];
            if(commonSigma > 0) v += common[stripGroup[i]][cell - minCell];
            pEvent.AddValByStrip(strips[i], cell, stripScale[i] * v);
        }
    }
    return fwk::VModule::eSuccess;
}

fwk::VModule::EResultFlag TPCNoiseGenerator::Finish() {
    return fwk::VModule::eSuccess;
}
