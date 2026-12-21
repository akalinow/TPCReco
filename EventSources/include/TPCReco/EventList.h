#ifndef TPCRECO_EVENTSOURCES_EVENT_LIST_H_
#define TPCRECO_EVENTSOURCES_EVENT_LIST_H_

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include <boost/property_tree/ptree.hpp>

class EventSourceBase;

/// One event of an event list (input.eventList), used by tpcReco and tpcWebGUI.
struct ListedEvent {
  long runId{-1};          // run id YYYYMMDDhhmmss (eventraw::EventInfo::GetRunId()), -1: any run
  long entry{-1};          // entry (frame) of the event in its GRAW chunk, -1: unknown
  unsigned long eventId{0};
  bool hasRun() const { return runId>=0; }
  bool hasEntry() const { return entry>=0; }
};

/// Reads an event list file. One event per line, fields separated by commas and/or spaces:
///   runId , entry , eventId   (e.g. the processing logs: run id YYYYMMDDhhmmss, entry in the chunk, event id)
///   runId , eventId
///   eventId                   (any run)
/// Empty lines and lines starting with '#' are skipped; the order of the file is kept.
/// Throws std::runtime_error when the file cannot be opened or a line cannot be parsed.
std::vector<ListedEvent> readEventList(const std::string & fileName);

/// Number of frames in a GRAW file (all chunks of a run but the last have the same number).
/// Returns 0 when the file cannot be read.
std::size_t grawFramesPerChunk(const std::string & grawFile);

/// GRAW chunk of a listed event with a known entry: (eventId - entry)/framesPerChunk,
/// -1 when it cannot be computed (no entry, framesPerChunk 0, eventId < entry).
int listedEventChunk(const ListedEvent & aEvent, std::size_t framesPerChunk);

/// Event list for stepping through the listed events (tpcGUI, tpcWebGUI): every line needs
/// 'runId , entry , eventId', as the GRAW chunk of each event is opened. Throws std::runtime_error.
std::vector<ListedEvent> readNavigableEventList(const std::string & fileName);

/// Directory with the run directories of the listed events: input.eventListDataPath, otherwise the
/// directory above the run directory of the first file of input.dataFile; empty when neither is given.
std::string eventListDataDir(const boost::property_tree::ptree & aConfig);

/// Opens the GRAW chunk of a listed event (found from runId and entry in a data directory and its
/// subdirectories) and loads the event. The number of frames per chunk is cached per run.
class ListedEventLoader {
public:
  void setDataDir(const std::string & aDataDir);
  const std::string & getDataDir() const { return myDataDir; }

  /// GRAW files of the chunk of the event (one per AsAd stream); empty and an error message when not found.
  /// chunk (optional): the chunk number, -1 when it cannot be computed
  std::vector<std::string> chunkFiles(const ListedEvent & aEvent, std::string & error, int * chunk = nullptr);

  /// Loads the event into the event source, opening its chunk unless the source reads it already.
  /// Returns an error message, empty on success. isOpened (optional): the chunk was found and read.
  std::string load(EventSourceBase & aSource, const ListedEvent & aEvent, bool * isOpened = nullptr);

  /// number of frames per chunk of a run (from its chunk 0, cached), 0 when the run is not found
  std::size_t framesPerChunk(long runId);

private:
  std::string myDataDir;
  std::map<long, std::size_t> myFramesPerChunk;
  std::map<std::pair<long, int>, std::vector<std::string> > myChunkFiles; ///< (run, chunk) -> files
};

/// input.eventList without input.dataFile: sets input.dataFile (and input.singleAsadGrawFile) to the GRAW
/// chunk of the first listed event found by the loader, so that the event source (and FileOutput) can be
/// made from the configuration. Nothing is changed when input.dataFile is given or the list is empty.
/// Throws std::runtime_error when no data directory is set or no listed event has GRAW files.
void setDataFileFromEventList(boost::property_tree::ptree & aConfig, const std::vector<ListedEvent> & events,
                              ListedEventLoader & aLoader);

#endif // TPCRECO_EVENTSOURCES_EVENT_LIST_H_
