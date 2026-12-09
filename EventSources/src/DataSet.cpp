#include <sstream>
#include <stdexcept>

#include <boost/filesystem.hpp>
#include <boost/property_tree/json_parser.hpp>

#include "TPCReco/DataSet.h"
#include "TPCReco/ResourcePath.h"

namespace fs = boost::filesystem;

namespace {
boost::property_tree::ptree readDataSet(const std::string & jsonPath){

  boost::property_tree::ptree aDataSet;
  try { boost::property_tree::read_json(jsonPath, aDataSet); }
  catch(const std::exception & e){
    throw std::runtime_error("Cannot read the data set "+jsonPath+": "+e.what());
  }
  return aDataSet;
}
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
std::string DataSet::name(const std::string & jsonPath){

  return readDataSet(jsonPath).get<std::string>("name", fs::path(jsonPath).stem().string());
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
boost::property_tree::ptree DataSet::apply(const boost::property_tree::ptree & aStartConfig,
                                           const std::string & jsonPath){

  const boost::property_tree::ptree aDataSet = readDataSet(jsonPath);
  const fs::path baseDir = fs::path(jsonPath).parent_path();
  auto relativeTo = [&baseDir](const std::string & path){
    return path.empty() || fs::path(path).is_absolute() ? path : (baseDir/path).string();
  };

  boost::property_tree::ptree aConfig = aStartConfig;
  for(const std::string key: {"eventList", "eventListDataPath", "geometryFile", "dataFile"}){
    auto value = aDataSet.get_optional<std::string>("input."+key);
    if(!value || value->empty()) continue;
    std::string path = *value;
    if(key=="dataFile"){ // comma separated files
      std::stringstream aStream(*value);
      std::string item;
      path.clear();
      while(std::getline(aStream, item, ',')) path += (path.empty() ? "" : ",") + relativeTo(item);
    }
    else if(key=="geometryFile"){ // a resources file or a path relative to the data set
      path = ResourcePath::resolve(*value);
      if(!fs::exists(path)) path = relativeTo(*value);
    }
    else path = relativeTo(path);
    aConfig.put("input."+key, path);
  }
  for(const std::string group: {"conditions", "pedestal", "hitFilter", "beamParameters"}){
    auto aGroup = aDataSet.get_child_optional(group);
    if(!aGroup) continue;
    for(const auto & item: *aGroup) aConfig.put(group+"."+item.first, item.second.data());
  }

  // the data set defines the input: an event list or the files of a run
  const bool hasEventList = !aDataSet.get<std::string>("input.eventList", "").empty();
  const bool hasDataFile = !aDataSet.get<std::string>("input.dataFile", "").empty();
  if(hasEventList) aConfig.put("input.dataFile", "");
  else if(hasDataFile){
    aConfig.put("input.eventList", "");
    aConfig.put("input.singleAsadGrawFile", aConfig.get<std::string>("input.dataFile").find(',')!=std::string::npos);
  }
  else throw std::runtime_error("The data set "+jsonPath+" has neither an event list nor data files.");
  return aConfig;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
