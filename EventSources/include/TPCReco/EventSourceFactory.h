#pragma once
#ifndef EventSourceFactory_h
#define EventSourceFactory_h

//**********************************************************************************************************
//
//
//
// THIS FUNCTION WILL NOT COMPILE IF IT'S DEFINITION IS SEPARATED INTO A .cpp FILE!!!
//
//
//
//**********************************************************************************************************

#include "EventSourceBase.h"
#include <boost/property_tree/json_parser.hpp>

#include "TPCReco/GUI_commons.h"
#include "TPCReco/colorText.h"

#include <cstdlib>
#include <iostream>
#include <fstream>
#include <iomanip>
#include <vector>

#include <boost/filesystem.hpp>

#ifdef WITH_GET
#include "TPCReco/EventSourceGRAW.h"
#include "TPCReco/EventSourceMultiGRAW.h"
#endif
#include "TPCReco/EventSourceROOT.h"
#include "TPCReco/EventSourceMC.h"
#include "TPCReco/RunController.h"
#include "TPCReco/TrackBuilder.h"
#include "TPCReco/GainMap.h"

namespace EventSourceFactory {
	inline std::shared_ptr<EventSourceBase> makeEventSourceObject(boost::property_tree::ptree& myConfig) {
		std::string dataFileName = myConfig.get<std::string>("input.dataFile");
		std::string geometryFileName = myConfig.get<std::string>("input.geometryFile");
		long int nEvents = myConfig.get<long int>("input.readNEvents");

		std::shared_ptr<EventSourceBase> myEventSource; 

		if (dataFileName.empty() || geometryFileName.empty()) {
			std::cerr << "No data or geometry file path provided." << _endl_;
			exit(1);
		}

		// parse dataFile string for comma separated files
		std::vector<boost::filesystem::path> dataFileVec, dataFilePaths;

		size_t pos = 0;
		std::string token;
		std::string tmp_dataFileName = dataFileName;
		while ((pos = tmp_dataFileName.find(",")) != std::string::npos) {
			token = tmp_dataFileName.substr(0, pos);
			dataFilePaths.push_back(token);
			tmp_dataFileName.erase(0, pos + 1);
		}
		if(tmp_dataFileName.size()) dataFilePaths.push_back(tmp_dataFileName);
		
		#ifdef WITH_GET
        bool all_graw=false;
		#endif

		bool fromGenerator = myConfig.get<bool>("input.fromGenerator");
		for (auto filePath : dataFilePaths) {
			if (!boost::filesystem::exists(filePath) && !fromGenerator) {
				std::cerr << KRED << "Invalid data path. No such file or directory: " << RST << filePath << _endl_;
				exit(1);
				}
#ifdef WITH_GET
			all_graw = boost::filesystem::is_regular_file(filePath) && filePath.string().find(".graw") != std::string::npos;
#endif
			dataFileVec.push_back(filePath);
		}

		if (dataFileVec.size() == 1 && boost::filesystem::is_regular_file(dataFileVec[0]) && dataFileName.find(".root") != std::string::npos) {
			myConfig.put("transient.onlineFlag", false);
			myEventSource = std::make_shared<EventSourceROOT>(geometryFileName);
			myConfig.put("transient.eventType", event_type::EventSourceROOT);
			EventSourceROOT* aRootEventSrc = dynamic_cast<EventSourceROOT*>(myEventSource.get());
			aRootEventSrc->configurePedestal(myConfig.find("pedestal")->second);
		}
		else if (dataFileVec.size() == 1 && fromGenerator) {
			std::string controllerConfigPath;
			std::cout << KBLU << "Data from MC generator." << RST << std::endl;
			controllerConfigPath = myConfig.get<std::string>("input.controllerConfigPath");

			boost::property_tree::ptree controllerConfig;
			try {
				boost::property_tree::read_json(controllerConfigPath, controllerConfig);
			} catch (const std::exception& e) {
				std::cerr << KRED << "Error reading controller config file: " << RST << controllerConfigPath << std::endl;
				std::cerr << e.what() << std::endl;
				exit(1);
			}
			auto runController = std::make_shared<fwk::RunController>();
			runController -> Init(controllerConfig);
			myEventSource = std::make_shared<EventSourceMC>(geometryFileName, runController, nEvents);
			myConfig.put("transient.onlineFlag", false);
			myConfig.put("transient.eventType", event_type::EventSourceMC);
		}		
#ifdef WITH_GET
		else if (all_graw) {
			myConfig.put("transient.onlineFlag", false);
			if (myConfig.get<bool>("input.singleAsadGrawFile")) {
				myEventSource = std::make_shared<EventSourceMultiGRAW>(geometryFileName);
				myConfig.put("transient.eventType", event_type::EventSourceMultiGRAW);				
			}
			else {
				myEventSource = std::make_shared<EventSourceGRAW>(geometryFileName);
				myConfig.put("transient.eventType", event_type::EventSourceGRAW);
				dynamic_cast<EventSourceGRAW*>(myEventSource.get())->setFrameLoadRange(myConfig.get<int>("input.frameLoadRange"));
				if (dataFileVec.size() > 1) {
					std::cerr << KRED << "Provided too many GRAW files. Expected 1. dataFile: " << RST << dataFileName << _endl_;
					exit(0);
				}
			}
			EventSourceGRAW* aGrawEventSrc = dynamic_cast<EventSourceGRAW*>(myEventSource.get());
			aGrawEventSrc->configurePedestal(myConfig.find("pedestal")->second);
		}
		else if (dataFileVec.size() == 1 && boost::filesystem::is_directory(dataFileVec[0])) {
			myConfig.put("transient.onlineFlag", true);
			if (myConfig.get<bool>("input.singleAsadGrawFile")) {
				myEventSource = std::make_shared<EventSourceMultiGRAW>(geometryFileName);
				myConfig.put("transient.eventType", event_type::EventSourceMultiGRAW);
			}
			else {
				myEventSource = std::make_shared<EventSourceGRAW>(geometryFileName);
				myConfig.put("transient.eventType", event_type::EventSourceGRAW);
				dynamic_cast<EventSourceGRAW*>(myEventSource.get())->setFrameLoadRange(myConfig.get<int>("input.frameLoadRange"));
			}
			EventSourceGRAW* aGrawEventSrc = dynamic_cast<EventSourceGRAW*>(myEventSource.get());
			aGrawEventSrc->configurePedestal(myConfig.find("pedestal")->second);
		}

#endif
	 if(!myEventSource) {
			std::cerr << KRED << "Input source not known. DataFile: " << RST << dataFileName << _endl_;
#ifndef WITH_GET
			std::cerr << KRED << "and GRAW libraries not set." << RST << _endl_;
#endif
			exit(0);
		}

		// relative gain map of the readout plane, applied per hit after the 3D fit (data only:
		// the MC digitizer has a uniform gain)
		std::string gainMapFileName = myConfig.get<std::string>("input.gainMapFile", "");
		if (!gainMapFileName.empty()) {
			if (myConfig.get<event_type>("transient.eventType") == event_type::EventSourceMC) {
				std::cout << KBLU << "input.gainMapFile ignored for Monte Carlo input: " << RST << gainMapFileName << std::endl;
			}
			else {
				try {
					myEventSource->getGeometry()->SetGainMap(std::make_shared<const GainMap>(gainMapFileName));
					std::cout << KBLU << "Gain map: " << RST << gainMapFileName << std::endl;
				} catch (const std::exception& e) {
					std::cerr << KRED << e.what() << RST << std::endl;
					exit(1);
				}
			}
		}

		myEventSource->setNEventsToRead(nEvents);
		// reconstruction.enabled=false: no TrackBuilder, the events are only read (e.g. to dump them)
		if (myConfig.get<bool>("reconstruction.enabled", true)) {
			myEventSource->getEventFilter().setConditions(myConfig);
			myEventSource->setTrackBuilder(std::make_shared<TrackBuilder>(myConfig));
		}
		else {
			std::cout << KBLU << "Reconstruction switched off " << RST << "(reconstruction.enabled=false)" << std::endl;
			// a condition on the reconstructed prongs would reject every event
			boost::property_tree::ptree aFilterConfig = myConfig;
			auto aProngs = aFilterConfig.get_child_optional("eventFilter.recoProngs");
			if (aProngs && !aProngs->empty()) {
				std::cout << KBLU << "eventFilter.recoProngs ignored: " << RST << "no reconstruction" << std::endl;
				aProngs->clear();
			}
			myEventSource->getEventFilter().setConditions(aFilterConfig);
			myEventSource->setTrackBuilder(nullptr);
		}
		
		if (!myConfig.get<bool>("transient.onlineFlag")) {
			myEventSource->loadDataFile(dataFileName);
		}
		return myEventSource;
	}
};
#endif // !EventSourceFactory_h