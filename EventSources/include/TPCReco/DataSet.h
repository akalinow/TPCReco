#ifndef TPCRECO_EVENTSOURCES_DATA_SET_H_
#define TPCRECO_EVENTSOURCES_DATA_SET_H_

#include <string>

#include <boost/property_tree/ptree.hpp>

/// Data set: a JSON file describing the input of a job (the data sets of tpcWebGUI, web.dataSetDirs),
/// e.g. Analysis/python/HIgS_<year>_runs/*.json made by makeRunList.py:
///
///   "name", "description"                     (optional)
///   "input":  "eventList" + "eventListDataPath"  (an event list: GRAW chunks found by run id)
///             or "dataFile"                     (a run: comma separated GRAW files)
///             "geometryFile"
///   "conditions", "pedestal", "hitFilter", "beamParameters": settings of these groups
///
/// Relative paths are relative to the directory of the JSON file; the geometry file is also looked
/// up in the installation resources.
namespace DataSet {

/// The configuration aConfig with the settings of the data set jsonPath on top. The data set
/// defines the input: input.dataFile (and input.singleAsadGrawFile) or input.eventList with
/// input.eventListDataPath; the other one of the two is cleared.
/// Throws std::runtime_error when the file cannot be read or has neither an event list nor data files.
boost::property_tree::ptree apply(const boost::property_tree::ptree & aConfig, const std::string & jsonPath);

/// "name" of the data set, or the file name without extension.
std::string name(const std::string & jsonPath);

}

#endif // TPCRECO_EVENTSOURCES_DATA_SET_H_
