#include <cstdlib>
#include <iostream>

#include <TFile.h>
#include <TTree.h>
#include <TBranch.h>
#include <TKey.h>
#include <TSystem.h>

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>


#include "TPCReco/EventSourceBase.h"
#include "TPCReco/EventSourceMC.h"
#include "TPCReco/SimEvent.h"
#include "TPCReco/PEventTPC.h"
#include "TPCReco/EventTPC.h"
#include "TPCReco/Track3D.h"

#include "TPCReco/ConfigManager.h"
#include "TPCReco/InputFileHelper.h"
#include "TPCReco/FileOutput.h"
#include "TPCReco/MLTree.h"
#include "TPCReco/colorText.h"
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
FileOutput::FileOutput(boost::property_tree::ptree & aConfig) {

  init(aConfig);
}
////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
FileOutput::FileOutput() {}
////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////
void FileOutput::init(boost::property_tree::ptree aConfig){

  auto fileName = ConfigManager::getScalar<std::string>(aConfig, "output.fileName");
  if(fileName.find(".root")==std::string::npos){ 
    std::string inputFileName = aConfig.get<std::string>("input.dataFile","");
    fileName = InputFileHelper::makeOutputFileName(inputFileName, fileName);
  }

  myFileName = fileName;
  myOutputFilePtr = std::make_shared<TFile>(fileName.c_str(), "RECREATE");
  std::cout<<KBLU<<"Opening output stream to file: "<<RST<<fileName<<std::endl;

  myEventInfoPtr = std::make_shared<eventraw::EventInfo>();
  myPEventPtr = std::make_shared<PEventTPC>();
  myRecoEventPtr = std::make_shared<Track3D>();
  mySimEventPtr = std::make_shared<Track3D>();

  std::vector<std::string> treeNames = {"TPCData"};
  if(aConfig.get<bool>("output.mlTree", false)){
    myMLTree = std::make_shared<MLTree>(aConfig);
    treeNames.push_back("MLData");
  }
  auto autoSaveFreq = ConfigManager::getScalar<int>(aConfig, "output.autoSaveFrequency");
  for (const auto &treeName : treeNames) {
      myOutputTrees[treeName] = std::make_shared<TTree>(treeName.c_str(), "");
      myOutputTrees[treeName]->SetDirectory(myOutputFilePtr.get());
      if(treeName=="MLData") {
        myOutputTrees[treeName]->SetAutoSave(autoSaveFreq);
        myMLTree->book(myOutputTrees[treeName].get());
      }
      if(treeName=="TPCData") {
        myOutputTrees[treeName]->SetAutoSave(autoSaveFreq); 
        myOutputTrees[treeName]->Branch("EventInfo", myEventInfoPtr.get());
        myOutputTrees[treeName]->Branch("Event", myPEventPtr.get());
        myOutputTrees[treeName]->Branch("SimEvent", mySimEventPtr.get());
        myOutputTrees[treeName]->Branch("RecoEvent", myRecoEventPtr.get());
  }

  //setup OFF branches if there are any:
  auto disabledBranches = aConfig.get_child_optional("output.disabledBranches");
  if(disabledBranches) {
    std::cout<<KBLU<<"FileOutput::init disabling branches: "<<RST<<std::endl;
      for (const auto &br: *disabledBranches) {
          auto tree_branchName = std::string(br.second.data());
          auto treeName = tree_branchName.substr(0, tree_branchName.find('.'));
          auto branchName = tree_branchName.substr(tree_branchName.find('.')+1);
          std::cout<<"\t disabling branch: "<<tree_branchName<<std::endl;
          myOutputTrees[treeName]->SetBranchStatus(branchName.c_str(), false);
      }
    }
  }
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
FileOutput::~FileOutput() {

  std::cout<<KBLU<<"FileOutput::~FileOutput"<<RST
           <<" closing output file."<<std::endl;
  close();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void FileOutput::setRecoEvent(const Track3D & aRecTrack){

  *myRecoEventPtr = aRecTrack;
  
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void FileOutput::close(){

  if(!myOutputFilePtr){
     std::cout<<KRED<<"FileOutput::close"<<RST
	     <<" pointer to output file not set!"
	     <<std::endl;
     return;
  }
  myOutputFilePtr->cd();
  for(auto aTree: myOutputTrees) {
    if(aTree.second) {
      aTree.second->Write("", TObject::kOverwrite);
    }
  }
  myOutputFilePtr->Close();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void FileOutput::update(std::shared_ptr<EventSourceBase> aEventSource, const Track3D *aRecoEvent) {

  *myPEventPtr = *aEventSource->getCurrentPEvent();
  *myEventInfoPtr = aEventSource->getCurrentEvent()->GetEventInfo();
  *myRecoEventPtr = aRecoEvent ? *aRecoEvent : aEventSource->getRecoEvent();
  auto mcEventSource = std::dynamic_pointer_cast<EventSourceMC>(aEventSource);
  if(mcEventSource) *mySimEventPtr = mcEventSource->getGeneratedTrack();
  else *mySimEventPtr = *myRecoEventPtr; //Hack by AK to avoid troubles in ROOT->Python step

  //HACKS. Move to configuration
  double margin = 5; //[mm] margin from the drift cage limits to define fiducial volume
  double maxAbsZ = aEventSource->getGeometry()->GetDriftCageZmax() - margin;

  // MC: two prong (e.g. alpha + carbon) or three prong (e.g. three alpha) events;
  // data: all reconstructed tracks (one segment: e.g. alpha only, short tracks, dots)
  // without reconstruction (reconstruction.enabled=false) all data events are written, with an empty track
  const bool isRecoOff = !aRecoEvent && !aEventSource->getTrackBuilder();
  const auto nSegments = mySimEventPtr->getSegments().size();
  if(mcEventSource && nSegments!=2 && nSegments!=3) return;
  if(!mcEventSource && nSegments<1 && !isRecoOff) return;
  //Fiducial volume cut: ends of all segments inside the fiducial volume
  if(mcEventSource){
      for(const auto &aSegment: mySimEventPtr->getSegments()){
        bool isFiducial = std::abs(aSegment.getEnd().X())< 140 &&
                          std::abs(aSegment.getEnd().Y())< 90 &&
                          std::abs(aSegment.getEnd().Z())< maxAbsZ;
        if(!isFiducial) return;
      }
  }
  /////////////////////////

  if(myMLTree){
    myMLTree->set(*aEventSource->getCurrentEvent(), *myRecoEventPtr,
                  mcEventSource ? mySimEventPtr.get() : nullptr);
  }


  for(auto aTree: myOutputTrees) {
    if (aTree.second==nullptr) {
      std::cout << KRED << "FileOutput::update" << RST
                << " pointer to output tree not set for tree: "
                << aTree.first << std::endl;
      continue;
    }
    aTree.second->Fill();
  }
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool FileOutput::findRecoEvent(const eventraw::EventInfo & aKey,
                               eventraw::EventInfo & aInfo, Track3D & aRecoEvent){

  auto it = myOutputTrees.find("TPCData");
  if(it==myOutputTrees.end() || !it->second) return false;
  TTree *aTree = it->second.get();
  TBranch *infoBranch = aTree->GetBranch("EventInfo");
  TBranch *recoBranch = aTree->GetBranch("RecoEvent");
  if(!infoBranch || !recoBranch) return false;

  // the branches read into the objects used for writing: every update() sets
  // EventInfo and RecoEvent again before the next Fill()
  bool found = false;
  for(Long64_t iEntry=aTree->GetEntries()-1;iEntry>=0 && !found;--iEntry){
    if(infoBranch->GetEntry(iEntry)<=0) continue;
    if(myEventInfoPtr->GetRunId()!=aKey.GetRunId() ||
       myEventInfoPtr->GetEventId()!=aKey.GetEventId()) continue;
    if(recoBranch->GetEntry(iEntry)<=0) continue;
    aInfo = *myEventInfoPtr;
    aRecoEvent = *myRecoEventPtr;
    found = true;
  }
  return found;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void FileOutput::update(const eventraw::EventInfo & aEventInfoPtr,
                        const Track3D & aRecoEventPtr){

   *myEventInfoPtr = aEventInfoPtr;
   *myRecoEventPtr = aRecoEventPtr;

    for(auto aTree: myOutputTrees) {
    if(aTree.first=="MLData") continue; // needs the charge map: filled only by update(aEventSource)
    if (aTree.second==nullptr) {
      std::cout << KRED << "FileOutput::update" << RST
                << " pointer to output tree not set for tree: "
                << aTree.first << std::endl;
      continue;
    }
    aTree.second->Fill();
  }
}
//////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////
void FileOutput::update(std::shared_ptr<EventSourceBase> aEventSource,
                        const eventraw::EventInfo & aEventInfo,
                        const Track3D & aRecoEvent){

  *myPEventPtr = *aEventSource->getCurrentPEvent();
  *myEventInfoPtr = aEventInfo;
  *myRecoEventPtr = aRecoEvent;
  auto mcEventSource = std::dynamic_pointer_cast<EventSourceMC>(aEventSource);
  *mySimEventPtr = mcEventSource ? mcEventSource->getGeneratedTrack() : Track3D();

  for(auto aTree: myOutputTrees) {
    if(aTree.first=="MLData") continue; // ML tree is filled only by update(aEventSource)
    if (aTree.second==nullptr) {
      std::cout << KRED << "FileOutput::update" << RST
                << " pointer to output tree not set for tree: "
                << aTree.first << std::endl;
      continue;
    }
    aTree.second->Fill();
  }
}
//////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////
long FileOutput::keepLastEntryPerEvent(const std::string & fileName){

  TFile aInput(fileName.c_str(), "READ");
  if(aInput.IsZombie()) return 0;
  auto aTree = aInput.Get<TTree>("TPCData");
  if(!aTree || !aTree->GetBranch("EventInfo")) return 0;

  // last entry of each (run id, event id)
  auto aInfo = new eventraw::EventInfo();
  aTree->SetBranchAddress("EventInfo", &aInfo);
  TBranch *infoBranch = aTree->GetBranch("EventInfo");
  std::map<std::pair<long, unsigned long>, Long64_t> lastEntry;
  const Long64_t nEntries = aTree->GetEntries();
  for(Long64_t iEntry=0;iEntry<nEntries;++iEntry){
    if(infoBranch->GetEntry(iEntry)<=0) continue;
    lastEntry[{aInfo->GetRunId(), aInfo->GetEventId()}] = iEntry;
  }
  aTree->ResetBranchAddresses();
  delete aInfo;
  const long nRemoved = nEntries - static_cast<long>(lastEntry.size());
  if(nRemoved==0) return 0;
  std::vector<Long64_t> kept;
  for(const auto & item: lastEntry) kept.push_back(item.second);
  std::sort(kept.begin(), kept.end());

  // the new file next to the old one, then renamed over it
  const std::string tmpName = fileName + ".tmp";
  {
    TFile aOutput(tmpName.c_str(), "RECREATE");
    if(aOutput.IsZombie()) return 0;
    for(auto aObj: *aInput.GetListOfKeys()){
      auto aKey = static_cast<TKey*>(aObj);
      if(aOutput.GetListOfKeys()->FindObject(aKey->GetName())) continue; // the highest cycle only
      aOutput.cd();
      if(std::string(aKey->GetName())=="TPCData"){
        // CloneTree skips disabled branches (output.disabledBranches, e.g. Event.myChargeMap):
        // clone them too, disabled, so that the layout stays the same as in files not rewritten.
        // hadd drops the entries of files whose layout differs from the first file.
        std::vector<std::string> disabledNames;
        std::function<void(TObjArray*)> findDisabled = [&](TObjArray *aBranches){
          for(auto aBranchObj: *aBranches){
            auto aBranch = static_cast<TBranch*>(aBranchObj);
            if(aBranch->TestBit(kDoNotProcess)) disabledNames.push_back(aBranch->GetName());
            findDisabled(aBranch->GetListOfBranches());
          }
        };
        findDisabled(aTree->GetListOfBranches());
        aTree->SetBranchStatus("*", true);
        TTree *aNewTree = aTree->CloneTree(0);
        for(const auto & aName: disabledNames){
          aTree->SetBranchStatus(aName.c_str(), false);
          aNewTree->SetBranchStatus(aName.c_str(), false);
        }
        for(auto iEntry: kept){
          aTree->GetEntry(iEntry);
          aNewTree->Fill();
        }
        aNewTree->Write("", TObject::kOverwrite);
      }
      else if(std::string(aKey->GetClassName())=="TTree"){
        auto aOther = aInput.Get<TTree>(aKey->GetName());
        aOther->CloneTree(-1, "fast")->Write("", TObject::kOverwrite);
      }
      else {
        TObject *aCopy = aKey->ReadObj();
        aOutput.cd();
        aCopy->Write(aKey->GetName(), TObject::kOverwrite);
      }
    }
    aOutput.Close();
  }
  aInput.Close();
  if(gSystem->Rename(tmpName.c_str(), fileName.c_str())!=0){
    std::cout<<KRED<<"FileOutput::keepLastEntryPerEvent"<<RST<<" cannot replace "<<fileName
             <<" by "<<tmpName<<std::endl;
    return 0;
  }
  std::cout<<KBLU<<"FileOutput::keepLastEntryPerEvent: "<<RST<<fileName<<": "<<lastEntry.size()
           <<" events kept, "<<nRemoved<<" earlier saves of the same events removed"<<std::endl;
  return nRemoved;
}
