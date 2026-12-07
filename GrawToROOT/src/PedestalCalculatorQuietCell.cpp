#include <algorithm>
#include <vector>

#include "TPCReco/PedestalCalculatorQuietCell.h"

///////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////
int PedestalCalculatorQuietCell::CorrectEvent(PEventTPC &aEvent){

  corrections.clear();
  if(!myGeometryPtr) return 0;

  const int nDirs = PEventTPC::max_strip_dirs, nStrips = PEventTPC::max_strip_numbers + 1;
  const int nCells = PEventTPC::max_strip_time_cells;
  const auto &chargeMap = aEvent.GetChargeMap();
  auto at = [nStrips, nCells](int dir, int strip, int cell) {
    return (static_cast<size_t>(dir) * nStrips + strip) * nCells + cell; };
  auto inRange = [nDirs, nStrips, nCells](int dir, int strip, int cell) {
    return dir >= 0 && dir < nDirs && strip >= 0 && strip < nStrips && cell >= 0 && cell < nCells; };

  // cells above threshold per direction and strip number (all sections), extended in time by +-maskCells
  std::vector<char> hot(static_cast<size_t>(nDirs) * nStrips * nCells, 0);
  for(const auto &item : chargeMap) {
    int dir, section, strip, cell;
    std::tie(dir, section, strip, cell) = item.first;
    if(item.second <= threshold || !inRange(dir, strip, cell)) continue;
    const int cMin = std::max(0, cell - maskCells), cMax = std::min(nCells - 1, cell + maskCells);
    std::fill(hot.begin() + at(dir, strip, cMin), hot.begin() + at(dir, strip, cMax) + 1, 1);
  }

  // ... and in strip number by +-maskStrips
  std::vector<char> mask(hot.size(), 0);
  for(int dir = 0; dir < nDirs; dir++)
    for(int strip = 0; strip < nStrips; strip++)
      for(int s = std::max(0, strip - maskStrips); s <= std::min(nStrips - 1, strip + maskStrips); s++) {
        const char *h = &hot[at(dir, s, 0)];
        char *m = &mask[at(dir, strip, 0)];
        for(int c = 0; c < nCells; c++) m[c] |= h[c];
      }

  // mean of the quiet cells per channel
  std::map<channelKey, std::pair<double, int>> quietSum;
  for(const auto &item : chargeMap) {
    int dir, section, strip, cell;
    std::tie(dir, section, strip, cell) = item.first;
    if(!inRange(dir, strip, cell)) continue;
    auto &acc = quietSum[channelKey(dir, section, strip)];
    if(!mask[at(dir, strip, cell)]) { acc.first += item.second; acc.second++; }
  }
  for(const auto &item : quietSum)
    if(item.second.second >= minCells) corrections[item.first] = item.second.first / item.second.second;

  // subtract it from all cells of the channel (collected first: AddValByStrip modifies the charge map)
  std::vector<std::tuple<std::shared_ptr<StripTPC>, int, double>> updates;
  for(const auto &item : chargeMap) {
    int dir, section, strip, cell;
    std::tie(dir, section, strip, cell) = item.first;
    auto it = corrections.find(channelKey(dir, section, strip));
    if(it == corrections.end()) continue;
    auto aStrip = myGeometryPtr->GetStripByDir(dir, section, strip);
    if(aStrip) updates.emplace_back(aStrip, cell, it->second);
  }
  for(const auto &u : updates) aEvent.AddValByStrip(std::get<0>(u), std::get<1>(u), -std::get<2>(u));

  return corrections.size();
}
///////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////
