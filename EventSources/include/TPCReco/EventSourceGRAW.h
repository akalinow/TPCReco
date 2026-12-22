#ifndef _EventSourceGRAW_H_
#define _EventSourceGRAW_H_

#include <map>
#include <memory>
#include <set>

#include "TPCReco/GrawFile.h"
#include "TPCReco/GrawFrame.h"

#include "TPCReco/CommonDefinitions.h"
#include "TPCReco/EventSourceBase.h"
#include "TPCReco/EventRaw.h"
#include "TPCReco/PedestalCalculatorGRAW.h"
#include "TPCReco/PedestalCalculatorQuietCell.h"
#include "TPCReco/PedestalCalculatorCommonMode.h"
#include <boost/property_tree/json_parser.hpp>

class EventSourceGRAW: public EventSourceBase {

public:

  EventSourceGRAW(){};
  
  EventSourceGRAW(const std::string & geometryFileName);
  
  ~EventSourceGRAW();

  void configurePedestal(const boost::property_tree::ptree &config);

  std::shared_ptr<TProfile> getPedestalProfilePerAsad(int coboId, int asadId) { return myPedestalCalculator.GetPedestalProfilePerAsad(coboId, asadId); }

  std::shared_ptr<TH1D> getFpnProfilePerAget(int coboId, int asadId, int agetId) { return myPedestalCalculator.GetFpnProfilePerAget(coboId, asadId, agetId); }

  // baseline subtracted from a cell of the current event: relative pedestal of the channel + average FPN of the AGET in that cell
  double getPedestalCorrection(int coboId, int asadId, int agetId, int chanId, int cell) { return myPedestalCalculator.GetPedestalCorrection(coboId, asadId, agetId, chanId, cell); }

  std::shared_ptr<eventraw::EventRaw> getCurrentEventRaw() { return myCurrentEventRaw; }

  void loadDataFile(const std::string & fileName);

  void loadFileEntry(unsigned long int iEntry);

  void loadEventId(unsigned long int eventIdx);

  inline void setFrameLoadRange(int range) {frameLoadRange=range;}

  /// file currently read
  const std::string & getFilePath() const { return myFilePath; }

  inline void setFillEventType(EventType type) {fillEventType=type;}

  static inline event_type getSourceType() { return event_type::EventSourceGRAW; }
  
private:
  
  bool loadGrawFrame(unsigned int iEntry, bool readFullEvent);
  void findEventFragments(unsigned long int eventIdx, unsigned int iInitialEntry);
  void collectEventFragments(unsigned int eventIdx);

  std::shared_ptr<EventTPC> getNextEvent();
  std::shared_ptr<EventTPC> getPreviousEvent();

protected: // needed for EventSourceMultiGRAW

  void fillEventFromFrame(graw::Frame & aGrawFrame);
  void fillEventRawFromFrame(graw::Frame & aGrawFrame);
  void checkEntryForFragments(unsigned int iEntry);

private:

  void findStartingIndex(unsigned long int size);

protected: // needed for EventSourceMultiGRAW

  // Read frame iEntry of a file: header only, or header and samples.
  // The result is stored in myDataFrame.
  bool readFrame(const std::string & filePath, unsigned int iEntry, bool readFullEvent);
  std::string getNextFilePath();
  unsigned int GRAW_EVENT_FRAGMENTS;
  PedestalCalculatorGRAW myPedestalCalculator;
  graw::Frame myDataFrame; //!
  std::shared_ptr<eventraw::EventRaw> myCurrentEventRaw{std::make_shared<eventraw::EventRaw>()};

private:

  graw::GrawFile myFile; //!
  graw::GrawFile myNextFile; //! next chunk of the run, opened on demand
  std::string myFilePath, myNextFilePath;
  std::map<unsigned int, std::set<unsigned int> > myFramesMap;
  std::map<unsigned int, std::set<unsigned int> > myASADMap;
  std::set<unsigned int> myReadEntriesSet;
  bool isFullFileScanned{false};

protected: // needed for EventSourceMultiGRAW

  bool removePedestal{true};

  // optional second passes of the pedestal subtraction, applied to the filled event in this order:
  // common mode of the quiet strips instead of the FPN (pedestal.commonMode), see PedestalCalculatorCommonMode,
  // then the quiet-cell correction (pedestal.quietCells), see PedestalCalculatorQuietCell
  bool commonModePedestal{false};
  PedestalCalculatorCommonMode myCommonModePedestal;
  bool quietCellPedestal{false};
  PedestalCalculatorQuietCell myQuietCellPedestal;
  void applySecondPassPedestal();

private:
  unsigned long int startingEventIndex{0};
  unsigned int frameLoadRange{100};

protected: // needed for EventSourceMultiGRAW
  EventType fillEventType{EventType::tpc};

};
#endif

