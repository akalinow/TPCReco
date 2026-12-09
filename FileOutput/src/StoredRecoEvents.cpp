#include <stdexcept>

#include <TBranch.h>
#include <TFile.h>
#include <TTree.h>

#include "TPCReco/EventInfo.h"
#include "TPCReco/Track3D.h"
#include "TPCReco/StoredRecoEvents.h"

/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
StoredRecoEvents::StoredRecoEvents(const std::string & fileName){

  myFile.reset(TFile::Open(fileName.c_str(), "READ"));
  if(!myFile || myFile->IsZombie()) throw std::runtime_error("Cannot open the file with reconstructed events "+fileName);
  for(const char *treeName: {"TPCData", "TPCRecoData"}){
    myTree = dynamic_cast<TTree*>(myFile->Get(treeName));
    if(myTree && myTree->GetBranch("EventInfo") && myTree->GetBranch("RecoEvent")) break;
    myTree = nullptr;
  }
  if(!myTree) throw std::runtime_error("No tree with EventInfo and RecoEvent branches (TPCData, TPCRecoData) in "+fileName);

  myInfo = new eventraw::EventInfo();
  myTrack = new Track3D();
  myTree->SetBranchAddress("EventInfo", &myInfo);
  myTree->SetBranchAddress("RecoEvent", &myTrack);

  TBranch *infoBranch = myTree->GetBranch("EventInfo"); // with its sub-branches
  for(Long64_t iEntry=0;iEntry<myTree->GetEntries();++iEntry){
    if(infoBranch->GetEntry(iEntry)<=0) continue;
    myIndex[{myInfo->GetRunId(), myInfo->GetEventId()}] = iEntry; // a later entry replaces an earlier one
  }
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
StoredRecoEvents::~StoredRecoEvents(){

  if(myTree) myTree->ResetBranchAddresses();
  delete myInfo;
  delete myTrack;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::vector<StoredRecoEvents::Key> StoredRecoEvents::keys() const {

  std::vector<Key> result;
  result.reserve(myIndex.size());
  for(const auto & item: myIndex) result.push_back(item.first);
  return result;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool StoredRecoEvents::contains(long runId, unsigned long eventId) const {

  return myIndex.count({runId, eventId})>0;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
const Track3D * StoredRecoEvents::get(long runId, unsigned long eventId){

  auto it = myIndex.find({runId, eventId});
  if(it==myIndex.end()) return nullptr;
  if(myTree->GetBranch("RecoEvent")->GetEntry(it->second)<=0) return nullptr;
  return myTrack;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
