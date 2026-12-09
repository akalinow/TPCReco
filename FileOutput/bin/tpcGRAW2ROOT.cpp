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
#include "TPCReco/EventSourceFactory.h"
#include "TPCReco/FileOutput.h"
#include "TPCReco/GrawChunkPath.h"
#include "TPCReco/StoredRecoEvents.h"
#include "TPCReco/colorText.h"

/////////////////////////////////////////////////////////////
// Input events:
//  - input.dataFile: all events of the input files (sequential loop),
//  - input.eventList (with input.eventListDataPath, without input.dataFile): the listed events,
//    read chunk by chunk from the GRAW files of their runs, as in tpcWebGUI and tpcReco,
//  - input.dataSet: a data set JSON (tpcWebGUI data sets): its settings and input (run or event list).
// input.recoEventFile: the tracks are read from this file (e.g. clicked in tpcWebGUI) instead of
// being reconstructed; only events with a stored track are written. Without input.dataFile and
// input.eventList, the events of this file are read from the GRAW files in input.eventListDataPath.
/////////////////////////////////////////////////////////////
namespace {

/// event located in its GRAW chunk
struct ChunkedEvent {
  long runId;
  int chunk;
  long entry; // -1: unknown
  unsigned long eventId;
  bool operator<(const ChunkedEvent & other) const {
    return std::tie(runId, chunk, entry, eventId) < std::tie(other.runId, other.chunk, other.entry, other.eventId);
  }
};

std::string joinFiles(const std::vector<std::string> & files){
  std::string fileList;
  for(const auto & aFile: files) fileList += (fileList.empty() ? "" : ",") + aFile;
  return fileList;
}

/// frames per GRAW chunk of a run (from its chunk 0), cached; 0 when the run is not found
std::size_t framesPerChunk(const std::string & dataDir, long runId){
  static std::map<long, std::size_t> cache;
  auto it = cache.find(runId);
  if(it==cache.end()){
    const std::vector<std::string> files = findGrawRunFiles(dataDir, runId, 0);
    it = cache.emplace(runId, files.empty() ? 0 : grawFramesPerChunk(files.front())).first;
    if(!it->second) std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<"no GRAW files of run "<<runId<<" in "<<dataDir<<std::endl;
  }
  return it->second;
}

/// the events of the event list, located in their chunks; nNotLocated: events without a chunk
std::vector<ChunkedEvent> chunkListedEvents(const std::string & eventListFile, const std::string & dataDir,
                                            unsigned long & nNotLocated){
  std::vector<ChunkedEvent> events;
  std::set<std::pair<long, unsigned long> > seen;
  for(const auto & aEvent: readEventList(eventListFile)){
    if(!aEvent.hasRun() || !aEvent.hasEntry()){
      throw std::runtime_error("input.eventList without input.dataFile needs 'runId , entry , eventId' lines: "+eventListFile);
    }
    if(!seen.insert({aEvent.runId, aEvent.eventId}).second) continue; // listed twice
    const int chunk = listedEventChunk(aEvent, framesPerChunk(dataDir, aEvent.runId));
    if(chunk<0){ ++nNotLocated; continue; }
    events.push_back({aEvent.runId, chunk, aEvent.entry, aEvent.eventId});
  }
  return events;
}

/// the events of the file with tracks, located in their chunks (event id / frames per chunk)
std::vector<ChunkedEvent> chunkStoredEvents(const StoredRecoEvents & aStore, const std::string & dataDir,
                                            unsigned long & nNotLocated){
  std::vector<ChunkedEvent> events;
  for(const auto & key: aStore.keys()){
    const std::size_t nFrames = framesPerChunk(dataDir, key.first);
    if(!nFrames){ ++nNotLocated; continue; }
    const int chunk = key.second/nFrames;
    events.push_back({key.first, chunk, long(key.second - chunk*nFrames), key.second});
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

  // events located in GRAW chunks: event list, or the events of the file with tracks
  const std::string eventListFile = myConfig.get<std::string>("input.eventList", "");
  const std::string dataDir = myConfig.get<std::string>("input.eventListDataPath", "");
  const bool isSequential = !myConfig.get<std::string>("input.dataFile", "").empty();
  std::vector<ChunkedEvent> chunkedEvents;
  unsigned long nNotLocated = 0;
  if(!isSequential){
    if(eventListFile.empty() && !myStoredEvents){
      std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<"no input: set input.dataFile, input.eventList, input.dataSet or input.recoEventFile"<<std::endl;
      return 1;
    }
    if(dataDir.empty()){
      std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<"input.eventList or input.recoEventFile without input.dataFile needs input.eventListDataPath"<<std::endl;
      return 1;
    }
    try {
      chunkedEvents = eventListFile.size() ? chunkListedEvents(eventListFile, dataDir, nNotLocated) :
                                             chunkStoredEvents(*myStoredEvents, dataDir, nNotLocated);
    }
    catch(const std::exception & e){
      std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<e.what()<<std::endl;
      return 1;
    }
    if(myStoredEvents){ // only events with a stored track
      const auto aEnd = std::remove_if(chunkedEvents.begin(), chunkedEvents.end(), [&](const ChunkedEvent & aEvent){
        return !myStoredEvents->contains(aEvent.runId, aEvent.eventId); });
      if(aEnd!=chunkedEvents.end()){
        std::cout<<KBLU<<"Event list: "<<RST<<chunkedEvents.end()-aEnd<<KBLU<<" listed events without a track in "<<RST
                 <<recoEventFile<<KBLU<<" skipped"<<RST<<std::endl;
      }
      chunkedEvents.erase(aEnd, chunkedEvents.end());
    }
    std::sort(chunkedEvents.begin(), chunkedEvents.end()); // one pass over each chunk
    std::vector<std::string> files;
    for(const auto & aEvent: chunkedEvents){ // the event source is made for the chunk of the first event
      files = findGrawRunFiles(dataDir, aEvent.runId, aEvent.chunk);
      if(files.size()) break;
    }
    if(files.empty()){
      std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<"no GRAW files of the selected events in "<<dataDir<<std::endl;
      return 1;
    }
    myConfig.put("input.dataFile", joinFiles(files));
    myConfig.put("input.singleAsadGrawFile", files.size()>1);
    if(outputStem.empty()) outputStem = boost::filesystem::path(eventListFile.size() ? eventListFile : recoEventFile).stem().string();
    // output file name from the list / data set instead of the GRAW files of the first event
    const std::string fileName = myConfig.get<std::string>("output.fileName");
    if(fileName.find(".root")==std::string::npos) myConfig.put("output.fileName", fileName+"_"+outputStem+".root");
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

  if(isSequential){
    while(myEventSource->getNextEventLoop()) writeEvent();
  }
  else {
    // chunk by chunk
    const long maxNevents = myConfig.get<long>("input.readNEvents");
    auto passesEventFilter = [&](){
      return !myEventSource->getEventFilter().isEnabled() || myEventSource->getEventFilter().pass(*myEventSource);
    };
    unsigned long nFound = 0, nMissing = 0, nFiltered = 0, nProcessed = 0;
    long currentRun = -1;
    int currentChunk = -1;
    bool isChunkLoaded = false;
    std::string openFiles = myConfig.get<std::string>("input.dataFile");
    for(const auto & aEvent: chunkedEvents){
      if(maxNevents>=0 && (long)nProcessed>=maxNevents) break;
      if(aEvent.runId!=currentRun || aEvent.chunk!=currentChunk){
        currentRun = aEvent.runId;
        currentChunk = aEvent.chunk;
        const std::vector<std::string> files = findGrawRunFiles(dataDir, currentRun, currentChunk);
        isChunkLoaded = files.size()>0;
        if(isChunkLoaded && joinFiles(files)!=openFiles){
          openFiles = joinFiles(files);
          myEventSource->loadDataFile(openFiles);
        }
        if(isChunkLoaded) std::cout<<KBLU<<"tpcGRAW2ROOT: run "<<RST<<currentRun<<KBLU<<" chunk "<<RST<<currentChunk<<std::endl;
        else std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<"no chunk "<<currentChunk<<" of run "<<currentRun<<" in "<<dataDir<<std::endl;
      }
      ++nProcessed;
      if(!isChunkLoaded){ ++nMissing; continue; }
      // the entry first, then the search by event id (loadEventId needs a loaded entry)
      const long nEntries = myEventSource->numberOfEvents();
      myEventSource->loadFileEntry(aEvent.entry>=0 && aEvent.entry<nEntries ? aEvent.entry : 0);
      if(myEventSource->currentEventId()!=aEvent.eventId) myEventSource->loadEventId(aEvent.eventId);
      if(myEventSource->currentEventId()!=aEvent.eventId ||
         myEventSource->getCurrentEvent()->GetEventInfo().GetRunId()!=aEvent.runId){
        std::cerr<<KRED<<"tpcGRAW2ROOT: "<<RST<<"event "<<aEvent.eventId<<" of run "<<aEvent.runId<<" not found"<<std::endl;
        ++nMissing;
        continue;
      }
      ++nFound;
      if(!passesEventFilter()){ ++nFiltered; continue; }
      writeEvent();
    }
    std::cout<<KBLU<<"tpcGRAW2ROOT: "<<RST<<nFound<<KBLU<<" of "<<RST<<chunkedEvents.size()+nNotLocated
             <<KBLU<<" events found, "<<RST<<nMissing+nNotLocated<<KBLU<<" not found, "<<RST<<nFiltered
             <<KBLU<<" rejected by the event filter"<<RST<<std::endl;
  }
  std::cout<<KBLU<<"tpcGRAW2ROOT: "<<RST<<nWritten<<KBLU<<" events passed to the output"<<RST;
  if(myStoredEvents) std::cout<<KBLU<<", "<<RST<<nNoTrack<<KBLU<<" without a track in "<<RST<<recoEventFile;
  std::cout<<std::endl;
  return 0;
}
/////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////
