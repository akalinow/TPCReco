#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include <boost/filesystem.hpp>

#include "TPCReco/ConfigManager.h"
#include "TPCReco/DataSet.h"
#include "TPCReco/EventList.h"
#include "TPCReco/EventLoop.h"
#include "TPCReco/EventSourceFactory.h"
#include "TPCReco/FileOutput.h"
#include "TPCReco/GrawChunkPath.h"
#include "TPCReco/StoredRecoEvents.h"
#include "TPCReco/colorText.h"

/////////////////////////////////////////////////////////////
// Input events:
//  - input.dataFile: all events of the input files (sequential loop),
//  - input.eventList: every listed event, read chunk by chunk from the GRAW files of its run in
//    input.eventListDataPath (default: the directory above the run directory of input.dataFile;
//    input.dataFile may be empty); the same selection as in tpcReco, tpcGUI and tpcWebGUI (EventLoop),
//  - input.dataSet: a data set JSON (tpcWebGUI data sets): its settings and input (run or event list).
// input.recoEventFile: the tracks are read from this file (e.g. clicked in tpcWebGUI) instead of
// being reconstructed; only events with a stored track are written. Without input.dataFile and
// input.eventList, the events of this file are read from the GRAW files in input.eventListDataPath.
/////////////////////////////////////////////////////////////
namespace {
/// the events of the file with tracks, with their entry in the GRAW chunk (event id - chunk*frames per chunk)
std::vector<ListedEvent> locateStoredEvents(const StoredRecoEvents & aStore, ListedEventLoader & aLoader,
                                            unsigned long & nNotLocated){
  std::vector<ListedEvent> events;
  for(const auto & key: aStore.keys()){
    const std::size_t nFrames = aLoader.framesPerChunk(key.first);
    if(!nFrames){
      std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<"no GRAW files of run "<<key.first<<" in "<<aLoader.getDataDir()<<std::endl;
      ++nNotLocated;
      continue;
    }
    ListedEvent aEvent;
    aEvent.runId = key.first;
    aEvent.eventId = key.second;
    aEvent.entry = key.second%nFrames;
    events.push_back(aEvent);
  }
  return events;
}
}
/////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////
int main(int argc, char** argv) {

  ConfigManager cm;
  boost::property_tree::ptree myConfig = cm.getConfig(argc, argv);

  std::string outputStem; // output name for event lists and data sets
  const std::string dataSetFile = myConfig.get<std::string>("input.dataSet", "");
  if(!dataSetFile.empty()){
    try { myConfig = DataSet::apply(myConfig, dataSetFile); }
    catch(const std::exception & e){
      std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<e.what()<<std::endl;
      return 1;
    }
    outputStem = boost::filesystem::path(dataSetFile).stem().string();
    std::cout<<KBLU<<"Data set: "<<RST<<DataSet::name(dataSetFile)<<KBLU<<" ("<<RST<<dataSetFile<<KBLU<<")"<<RST<<std::endl;
  }

  std::unique_ptr<StoredRecoEvents> myStoredEvents;
  const std::string recoEventFile = myConfig.get<std::string>("input.recoEventFile", "");
  if(!recoEventFile.empty()){
    try { myStoredEvents = std::make_unique<StoredRecoEvents>(recoEventFile); }
    catch(const std::exception & e){
      std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<e.what()<<std::endl;
      return 1;
    }
    std::cout<<KBLU<<"Tracks from "<<RST<<recoEventFile<<KBLU<<": "<<RST<<myStoredEvents->size()<<KBLU<<" events"<<RST<<std::endl;
  }

  // input events (EventLoop, the same selection as in tpcReco, tpcGUI and tpcWebGUI): the input files,
  // every event of input.eventList, or without both the events of the file with tracks
  const std::string eventListFile = myConfig.get<std::string>("input.eventList", "");
  const bool hasDataFile = !myConfig.get<std::string>("input.dataFile", "").empty();
  EventLoop myEventLoop;
  try {
    if(eventListFile.size() || (myStoredEvents && !hasDataFile)){
      std::vector<ListedEvent> events;
      unsigned long nNotLocated = 0;
      if(eventListFile.size()) events = readEventList(eventListFile);
      else {
        ListedEventLoader aLoader;
        aLoader.setDataDir(eventListDataDir(myConfig));
        if(aLoader.getDataDir().empty()) throw std::runtime_error("input.recoEventFile without input.dataFile needs input.eventListDataPath");
        events = locateStoredEvents(*myStoredEvents, aLoader, nNotLocated);
        if(nNotLocated) std::cout<<KBLU<<"tpcGRAW2ROOT: "<<RST<<nNotLocated<<KBLU<<" events of "<<RST<<recoEventFile<<KBLU<<" not located"<<RST<<std::endl;
      }
      if(myStoredEvents){ // only events with a stored track
        const auto aEnd = std::remove_if(events.begin(), events.end(), [&](const ListedEvent & aEvent){
          return !myStoredEvents->contains(aEvent.runId, aEvent.eventId); });
        if(aEnd!=events.end()){
          std::cout<<KBLU<<"Event list: "<<RST<<events.end()-aEnd<<KBLU<<" listed events without a track in "<<RST
                   <<recoEventFile<<KBLU<<" skipped"<<RST<<std::endl;
        }
        events.erase(aEnd, events.end());
      }
      myEventLoop.init(myConfig, events, "", EventLoop::order_type::chunked,
                       eventListFile.size() ? eventListFile : recoEventFile);
      if(outputStem.empty()) outputStem = boost::filesystem::path(eventListFile.size() ? eventListFile : recoEventFile).stem().string();
      // output file name from the list / data set instead of the GRAW files of the first event
      const std::string fileName = myConfig.get<std::string>("output.fileName");
      if(fileName.find(".root")==std::string::npos) myConfig.put("output.fileName", fileName+"_"+outputStem+".root");
    }
    else if(!hasDataFile){
      throw std::runtime_error("no input: set input.dataFile, input.eventList, input.dataSet or input.recoEventFile");
    }
    else myEventLoop.init(myConfig, EventLoop::order_type::chunked);
  }
  catch(const std::exception & e){
    std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<e.what()<<std::endl;
    return 1;
  }

  std::shared_ptr<EventSourceBase> myEventSource = EventSourceFactory::makeEventSourceObject(myConfig);
  if(myStoredEvents){
    // tracks from the file: no reconstruction, and the events are selected by the file
    // (a filter on the reconstructed prongs would reject all of them)
    myEventSource->setTrackBuilder(nullptr);
    if(myEventSource->getEventFilter().isEnabled()){
      std::cout<<KBLU<<"tpcGRAW2ROOT: "<<RST<<"eventFilter switched off: events selected by input.recoEventFile"<<std::endl;
      myEventSource->getEventFilter().setEnabled(false);
    }
  }
  FileOutput myFileOutput(myConfig);

  unsigned long nWritten = 0, nNoTrack = 0;
  auto writeEvent = [&](){
    const Track3D *aTrack = nullptr;
    if(myStoredEvents){
      const auto & info = myEventSource->getCurrentEvent()->GetEventInfo();
      aTrack = myStoredEvents->get(info.GetRunId(), info.GetEventId());
      if(!aTrack){ ++nNoTrack; return; }
    }
    myFileOutput.update(myEventSource, aTrack);
    ++nWritten;
  };

  while(myEventLoop.next(*myEventSource)) writeEvent(); // at most input.readNEvents events
  myEventLoop.printSummary("tpcGRAW2ROOT");
  std::cout<<KBLU<<"tpcGRAW2ROOT: "<<RST<<nWritten<<KBLU<<" events passed to the output"<<RST;
  if(myStoredEvents) std::cout<<KBLU<<", "<<RST<<nNoTrack<<KBLU<<" without a track in "<<RST<<recoEventFile;
  std::cout<<std::endl;
  return 0;
}
/////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////
