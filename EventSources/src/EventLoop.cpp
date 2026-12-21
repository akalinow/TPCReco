#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <tuple>

#include "TPCReco/EventLoop.h"
#include "TPCReco/EventSourceBase.h"
#include "TPCReco/colorText.h"

/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void EventLoop::init(boost::property_tree::ptree & aConfig, order_type order){

  clear();
  myMaxEvents = aConfig.get<long>("input.readNEvents", -1);
  const std::string eventListFile = aConfig.get<std::string>("input.eventList", "");
  if(eventListFile.empty()) return;
  init(aConfig, readEventList(eventListFile), "", order, eventListFile);
  std::cout<<KBLU<<"Event list "<<RST<<eventListFile<<KBLU<<": "<<RST<<myEvents.size()<<KBLU<<" events";
  if(myLoader.getDataDir().size()) std::cout<<", GRAW files in "<<RST<<myLoader.getDataDir();
  std::cout<<RST<<std::endl;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void EventLoop::init(boost::property_tree::ptree & aConfig, std::vector<ListedEvent> events,
                     const std::string & dataDir, order_type order, const std::string & listName){

  clear();
  myListName = listName;
  myMaxEvents = aConfig.get<long>("input.readNEvents", -1);
  isListMode = true;
  myInputFiles = aConfig.get<std::string>("input.dataFile", "");
  myLoader.setDataDir(dataDir.size() ? dataDir : eventListDataDir(aConfig));

  const bool hasUnlocated = std::any_of(events.begin(), events.end(),
                                        [](const ListedEvent & aEvent){ return !aEvent.hasRun() || !aEvent.hasEntry(); });
  const bool hasLocated = std::any_of(events.begin(), events.end(),
                                      [](const ListedEvent & aEvent){ return aEvent.hasRun() && aEvent.hasEntry(); });
  if(hasUnlocated && myInputFiles.empty()){
    throw std::runtime_error("input.eventList: lines without 'runId , entry' need input.dataFile (the events are searched in its files)");
  }
  if(hasLocated && myLoader.getDataDir().empty()){
    throw std::runtime_error("input.eventList without input.dataFile needs input.eventListDataPath");
  }

  if(order==order_type::chunked){
    // each event once; the events without entry first (in the input files, by event id), then
    // the others by run, chunk and entry
    std::set<std::pair<long, unsigned long> > seen;
    std::vector<ListedEvent> unique;
    for(const auto & aEvent: events){
      if(seen.insert({aEvent.runId, aEvent.eventId}).second) unique.push_back(aEvent);
      else ++myNDuplicated;
    }
    std::vector<std::pair<int, ListedEvent> > keyed; // chunk (-1: no entry), event
    for(const auto & aEvent: unique){
      int chunk = -1;
      if(aEvent.hasRun() && aEvent.hasEntry()){
        std::string error;
        myLoader.chunkFiles(aEvent, error, &chunk);
      }
      keyed.push_back({chunk, aEvent});
    }
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto & a, const auto & b){
      const bool aLocated = a.second.hasEntry() && a.second.hasRun();
      const bool bLocated = b.second.hasEntry() && b.second.hasRun();
      if(aLocated!=bLocated) return bLocated; // events without entry first
      if(!aLocated) return a.second.eventId<b.second.eventId;
      return std::tie(a.second.runId, a.first, a.second.entry, a.second.eventId) <
             std::tie(b.second.runId, b.first, b.second.entry, b.second.eventId);
    });
    events.clear();
    for(const auto & item: keyed) events.push_back(item.second);
  }
  myEvents = std::move(events);

  // without input.dataFile: the event source reads the chunk of the first event that is found
  if(myInputFiles.empty() && myEvents.size()){
    setDataFileFromEventList(aConfig, myEvents, myLoader);
  }
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void EventLoop::clear(){

  isListMode = false;
  isStarted = false;
  myListName.clear();
  myInputFiles.clear();
  isInputFilesEntryLoaded = false;
  myEvents.clear();
  myPosition = -1;
  myNFound = myNMissing = myNFiltered = myNDuplicated = 0;
  myNGiven = 0;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool EventLoop::passesFilter(EventSourceBase & aSource) const {
  return !aSource.getEventFilter().isEnabled() || aSource.getEventFilter().pass(aSource);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool EventLoop::next(EventSourceBase & aSource){

  if(myMaxEvents>=0 && myNGiven>=myMaxEvents) return false;
  const bool isLoaded = nextEvent(aSource);
  if(isLoaded) ++myNGiven;
  return isLoaded;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool EventLoop::nextEvent(EventSourceBase & aSource){

  if(!isListMode){
    // the input files in file order; getNextEventLoop() skips the events rejected by the filter
    if(!isStarted){
      isStarted = true;
      aSource.loadFileEntry(0);
      if(passesFilter(aSource)) return true;
    }
    const unsigned long previousEventId = aSource.currentEventId();
    if(!aSource.getNextEventLoop()) return false;                // input.readNEvents reached
    if(aSource.currentEventId()==previousEventId) return false;  // end of the input
    return passesFilter(aSource);                                // the last event may be rejected
  }

  while(myPosition+1<(long)myEvents.size()){
    const std::string error = load(aSource, myPosition+1); // moves the position also when not found
    if(error.size()){
      ++myNMissing;
      std::cerr<<KRED<<"EventLoop: "<<RST<<error<<std::endl;
      continue;
    }
    ++myNFound;
    if(!passesFilter(aSource)){ ++myNFiltered; continue; }
    return true;
  }
  return false;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::string EventLoop::loadFromInputFiles(EventSourceBase & aSource, const ListedEvent & aEvent){

  // the source may read another chunk (an event with entry loaded before); the current path is one of
  // the input files (the last one with a file per AsAd board)
  const std::string currentPath = aSource.getCurrentPath();
  if(currentPath.empty() || myInputFiles.find(currentPath)==std::string::npos){
    aSource.loadDataFile(myInputFiles);
    isInputFilesEntryLoaded = false;
  }
  if(!isInputFilesEntryLoaded){
    aSource.loadFileEntry(0); // loadEventId needs a loaded entry
    isInputFilesEntryLoaded = true;
  }
  if(aSource.currentEventId()!=aEvent.eventId) aSource.loadEventId(aEvent.eventId);
  if(aSource.currentEventId()!=aEvent.eventId ||
     (aEvent.hasRun() && aSource.getCurrentEvent()->GetEventInfo().GetRunId()!=aEvent.runId)){
    return "Event list: event "+std::to_string(aEvent.eventId)+
           (aEvent.hasRun() ? " of run "+std::to_string(aEvent.runId) : std::string())+" not found in input.dataFile";
  }
  return "";
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::string EventLoop::load(EventSourceBase & aSource, long position){

  if(position<0 || position>=(long)myEvents.size()) return "No such event in the event list.";
  const ListedEvent & aEvent = myEvents[position];
  std::string error;
  if(aEvent.hasRun() && aEvent.hasEntry()){
    bool isOpened = false;
    error = myLoader.load(aSource, aEvent, &isOpened);
    isInputFilesEntryLoaded = false; // another chunk may be read now
  }
  else error = loadFromInputFiles(aSource, aEvent);
  myPosition = position;
  return error;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void EventLoop::printSummary(const std::string & appName) const {

  if(!isListMode) return;
  std::cout<<KBLU<<appName<<": event list "<<RST<<myListName<<KBLU<<": "<<RST<<myNFound<<KBLU<<" of "<<RST
           <<myEvents.size()<<KBLU<<" listed events found, "<<RST<<myNMissing<<KBLU<<" not found, "<<RST
           <<myNFiltered<<KBLU<<" rejected by the event filter";
  if(myNDuplicated) std::cout<<", "<<RST<<myNDuplicated<<KBLU<<" listed twice";
  std::cout<<RST<<std::endl;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
