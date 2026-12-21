#include <fstream>
#include <sstream>
#include <stdexcept>

#include <boost/filesystem.hpp>

#include "TPCReco/EventList.h"
#include "TPCReco/EventSourceBase.h"
#include "TPCReco/GrawChunkPath.h"
#include "TPCReco/GrawFile.h"

/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::vector<ListedEvent> readEventList(const std::string & fileName){

  std::ifstream in(fileName);
  if(!in) throw std::runtime_error("input.eventList: cannot open "+fileName);
  std::vector<ListedEvent> events;
  std::string line;
  unsigned long lineNumber = 0;
  while(std::getline(in, line)){
    ++lineNumber;
    std::string fieldsLine = line;
    for(auto & c : fieldsLine) if(c==',' || c=='\t' || c==';') c=' ';
    std::istringstream fields(fieldsLine);
    std::vector<std::string> items;
    std::string item;
    while(fields>>item) items.push_back(item);
    if(items.empty() || items.front()[0]=='#') continue;
    if(items.size()>3){
      throw std::runtime_error("input.eventList: more than 3 fields in line "+std::to_string(lineNumber)
                               +" of "+fileName+": "+line);
    }
    ListedEvent aEvent;
    try {
      std::size_t used = 0;
      auto number = [&used](const std::string & text){
        const long value = std::stol(text, &used);
        if(used!=text.size() || value<0) throw std::invalid_argument(text);
        return value;
      };
      aEvent.eventId = static_cast<unsigned long>(number(items.back()));
      if(items.size()>1) aEvent.runId = number(items.front());
      if(items.size()==3) aEvent.entry = number(items[1]);
    }
    catch(const std::exception &){
      throw std::runtime_error("input.eventList: cannot parse line "+std::to_string(lineNumber)
                               +" of "+fileName+": "+line);
    }
    events.push_back(aEvent);
  }
  return events;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::size_t grawFramesPerChunk(const std::string & grawFile){

  graw::GrawFile aFile;
  if(!aFile.open(grawFile)) return 0;
  return aFile.nFrames();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int listedEventChunk(const ListedEvent & aEvent, std::size_t framesPerChunk){

  if(!aEvent.hasEntry() || !framesPerChunk) return -1;
  if(aEvent.eventId<static_cast<unsigned long>(aEvent.entry)) return -1;
  return static_cast<int>((aEvent.eventId - aEvent.entry)/framesPerChunk);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::vector<ListedEvent> readNavigableEventList(const std::string & fileName){

  std::vector<ListedEvent> events = readEventList(fileName);
  for(const auto & aEvent: events){
    if(!aEvent.hasRun() || !aEvent.hasEntry()){
      throw std::runtime_error("input.eventList: expected 'runId , entry , eventId' lines in "+fileName
                               +" (event "+std::to_string(aEvent.eventId)+")");
    }
  }
  return events;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::string eventListDataDir(const boost::property_tree::ptree & aConfig){

  std::string dataDir = aConfig.get<std::string>("input.eventListDataPath", "");
  if(dataDir.size()) return dataDir;
  std::string firstFile = aConfig.get<std::string>("input.dataFile", "");
  firstFile = firstFile.substr(0, firstFile.find(','));
  if(firstFile.empty()) return "";
  return boost::filesystem::path(firstFile).parent_path().parent_path().string();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void ListedEventLoader::setDataDir(const std::string & aDataDir){

  if(aDataDir!=myDataDir){
    myFramesPerChunk.clear();
    myChunkFiles.clear();
  }
  myDataDir = aDataDir;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::size_t ListedEventLoader::framesPerChunk(long runId){

  auto it = myFramesPerChunk.find(runId);
  if(it!=myFramesPerChunk.end()) return it->second;
  const std::vector<std::string> files = findGrawRunFiles(myDataDir, runId, 0);
  const std::size_t nFrames = files.empty() ? 0 : grawFramesPerChunk(files.front());
  if(nFrames) myFramesPerChunk[runId] = nFrames;
  return nFrames;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::vector<std::string> ListedEventLoader::chunkFiles(const ListedEvent & aEvent, std::string & error, int * chunkPtr){

  error.clear();
  if(chunkPtr) *chunkPtr = -1;
  if(!aEvent.hasRun() || !aEvent.hasEntry()) {
    error = "Event list: event "+std::to_string(aEvent.eventId)+" without run id and entry";
    return {};
  }
  if(aEvent.eventId<static_cast<unsigned long>(aEvent.entry)){
    error = "Event list: event id "+std::to_string(aEvent.eventId)+" smaller than the entry";
    return {};
  }
  // chunk of the event: all chunks of a run have the same number of frames (but the last)
  const int chunk = listedEventChunk(aEvent, framesPerChunk(aEvent.runId));
  if(chunk<0){
    error = "Event list: no GRAW files of run "+std::to_string(aEvent.runId)+" in "+myDataDir;
    return {};
  }
  if(chunkPtr) *chunkPtr = chunk;
  // directory scans are slow on network disks: the files of a chunk are searched once
  auto it = myChunkFiles.find({aEvent.runId, chunk});
  if(it==myChunkFiles.end()) it = myChunkFiles.emplace(std::make_pair(aEvent.runId, chunk),
                                                       findGrawRunFiles(myDataDir, aEvent.runId, chunk)).first;
  const std::vector<std::string> & files = it->second;
  if(files.empty()){
    error = "Event list: no chunk "+std::to_string(chunk)+" of run "+std::to_string(aEvent.runId)+" in "+myDataDir;
  }
  return files;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::string ListedEventLoader::load(EventSourceBase & aSource, const ListedEvent & aEvent, bool * isOpened){

  if(isOpened) *isOpened = false;
  std::string error;
  const std::vector<std::string> files = chunkFiles(aEvent, error);
  if(files.empty()) return error;
  // the source reads this chunk already: its file name is one of the chunk files
  const std::string currentPath = aSource.getCurrentPath();
  bool isLoaded = false;
  for(const auto & aFile: files) isLoaded |= !currentPath.empty() && currentPath.find(aFile)!=std::string::npos;
  if(!isLoaded){
    std::string fileList;
    for(const auto & aFile: files) fileList += (fileList.empty() ? "" : ",") + aFile;
    aSource.loadDataFile(fileList);
  }
  if(isOpened) *isOpened = true;
  aSource.loadFileEntry(aEvent.entry);
  if(aSource.currentEventId()!=aEvent.eventId) aSource.loadEventId(aEvent.eventId);
  if(aSource.currentEventId()!=aEvent.eventId){
    return "Event list: event "+std::to_string(aEvent.eventId)+" not found in "+files.front();
  }
  return "";
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void setDataFileFromEventList(boost::property_tree::ptree & aConfig, const std::vector<ListedEvent> & events,
                              ListedEventLoader & aLoader){

  if(events.empty() || !aConfig.get<std::string>("input.dataFile", "").empty()) return;
  if(aLoader.getDataDir().empty()){
    throw std::runtime_error("input.eventList without input.dataFile needs input.eventListDataPath");
  }
  for(const auto & aEvent: events){
    std::string error;
    const std::vector<std::string> files = aLoader.chunkFiles(aEvent, error);
    if(files.empty()) continue;
    std::string fileList;
    for(const auto & aFile: files) fileList += (fileList.empty() ? "" : ",") + aFile;
    aConfig.put("input.dataFile", fileList);
    aConfig.put("input.singleAsadGrawFile", files.size()>1);
    return;
  }
  throw std::runtime_error("input.eventList: no GRAW files of the listed events in "+aLoader.getDataDir());
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
