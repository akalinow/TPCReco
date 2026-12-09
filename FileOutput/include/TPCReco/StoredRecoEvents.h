#ifndef TPCRECO_FILEOUTPUT_STORED_RECO_EVENTS_H_
#define TPCRECO_FILEOUTPUT_STORED_RECO_EVENTS_H_

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <Rtypes.h>

class TFile;
class TTree;
class Track3D;
namespace eventraw { class EventInfo; }

/// Reconstructed tracks stored in a ROOT file, e.g. the tracks clicked in tpcWebGUI (output file
/// TPCReco_*.root), read by event (run id, event id).
///
/// The file has a tree with the branches EventInfo and RecoEvent: TPCData (tpcWebGUI, tpcGRAW2ROOT)
/// or TPCRecoData (tpcReco --output.recoTree). When an event is stored more than once (e.g. clicked
/// again), the last entry is used.
class StoredRecoEvents {

public:

  using Key = std::pair<long, unsigned long>; // (run id, event id)

  /// Opens the file and indexes its events. Throws std::runtime_error when the file or the tree
  /// cannot be read.
  explicit StoredRecoEvents(const std::string & fileName);
  ~StoredRecoEvents();

  /// number of (distinct) events
  std::size_t size() const { return myIndex.size(); }

  /// events in (run id, event id) order
  std::vector<Key> keys() const;

  bool contains(long runId, unsigned long eventId) const;

  /// The stored track of the event; nullptr when the event is not in the file.
  /// The track is valid until the next call.
  const Track3D * get(long runId, unsigned long eventId);

private:

  std::unique_ptr<TFile> myFile;
  TTree *myTree{nullptr};
  eventraw::EventInfo *myInfo{nullptr};
  Track3D *myTrack{nullptr};
  std::map<Key, Long64_t> myIndex; // event -> last tree entry
};

#endif // TPCRECO_FILEOUTPUT_STORED_RECO_EVENTS_H_
