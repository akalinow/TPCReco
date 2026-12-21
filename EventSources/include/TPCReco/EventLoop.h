#ifndef TPCRECO_EVENTSOURCES_EVENT_LOOP_H_
#define TPCRECO_EVENTSOURCES_EVENT_LOOP_H_

#include <string>
#include <vector>

#include <boost/property_tree/ptree.hpp>

#include "TPCReco/EventList.h"

class EventSourceBase;

/// The events an application processes (tpcReco, tpcGRAW2ROOT) or shows (tpcGUI, tpcWebGUI), loaded
/// into its event source the same way in all of them:
///  - without input.eventList: the events of input.dataFile in file order;
///  - with input.eventList: every listed event, whatever input.dataFile is:
///      'runId , entry , eventId' lines: the GRAW chunk of the event is found in the data directory
///        (input.eventListDataPath; default: the directory above the run directory of input.dataFile)
///        and opened when needed;
///      'runId , eventId' and 'eventId' lines (no entry): the event is searched by its id in the files
///        of input.dataFile (an event of another run is not found).
///    input.dataFile may be empty when every line has an entry: the chunk of the first event is opened.
/// Usage: init() with the configuration before the event source is made from it, then next() (batch
/// processing) or load() (GUIs) with the event source.
class EventLoop {
public:
  enum class order_type {
    listed,  ///< the order of the list (GUIs: the arrows follow the list)
    chunked  ///< by run, chunk and entry, each event once: every chunk is read once (batch processing)
  };

  /// Reads the event selection (input.eventList) of aConfig. Without input.dataFile it sets
  /// input.dataFile and input.singleAsadGrawFile to the GRAW chunk of the first listed event, so that
  /// the event source can be made from aConfig. Throws std::runtime_error.
  void init(boost::property_tree::ptree & aConfig, order_type order);
  /// The same with the given events instead of input.eventList (e.g. the events of a file with tracks);
  /// an empty dataDir: the default data directory of aConfig; listName: for the messages.
  void init(boost::property_tree::ptree & aConfig, std::vector<ListedEvent> events,
            const std::string & dataDir, order_type order, const std::string & listName = "");
  /// no event list any more: the events of the files read by the event source
  void clear();

  bool isList() const { return isListMode; }
  std::size_t size() const { return myEvents.size(); }
  const ListedEvent & event(long position) const { return myEvents.at(position); }
  /// position of the event loaded last (0-based), -1: none
  long position() const { return myPosition; }
  const std::string & dataDir() const { return myLoader.getDataDir(); }

  /// Batch processing: loads the next event into aSource, skipping the events not found and those
  /// rejected by the event filter of aSource. Returns false when no event is left or input.readNEvents
  /// events were given.
  bool next(EventSourceBase & aSource);

  /// GUIs: loads the listed event at position (0-based) into aSource; the event filter is not applied.
  /// Returns an error message, empty on success.
  std::string load(EventSourceBase & aSource, long position);

  /// listed events processed by next(): found in the input, not found, rejected by the event filter
  unsigned long nFound() const { return myNFound; }
  unsigned long nMissing() const { return myNMissing; }
  unsigned long nFiltered() const { return myNFiltered; }
  /// one line summary of next() for event lists (nothing without a list)
  void printSummary(const std::string & appName) const;

private:
  bool passesFilter(EventSourceBase & aSource) const;
  bool nextEvent(EventSourceBase & aSource);
  /// loads an event without entry: searched by id in the input files
  std::string loadFromInputFiles(EventSourceBase & aSource, const ListedEvent & aEvent);

  bool isListMode{false};
  bool isStarted{false};
  std::string myListName;           ///< event list file (for the messages)
  std::string myInputFiles;         ///< input.dataFile given by the user
  bool isInputFilesEntryLoaded{false}; ///< an entry of the input files is loaded (needed by loadEventId)
  std::vector<ListedEvent> myEvents;
  long myPosition{-1};
  ListedEventLoader myLoader;
  unsigned long myNFound{0}, myNMissing{0}, myNFiltered{0}, myNDuplicated{0};
  long myMaxEvents{-1};             ///< input.readNEvents: events given by next(), -1: all
  long myNGiven{0};
};

#endif // TPCRECO_EVENTSOURCES_EVENT_LOOP_H_
