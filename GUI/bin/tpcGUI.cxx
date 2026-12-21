#include <cstdlib>
#include <iostream>
#include <vector>

#include <TROOT.h>
#include <TApplication.h>
#include <TH1F.h>
#include "TPCReco/MainFrame.h"


#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/xml_parser.hpp>
#include <boost/program_options.hpp>

#include "TPCReco/colorText.h"
#include "TPCReco/ConfigManager.h"


int main(int argc, char** argv) {

	ConfigManager cm;
	boost::property_tree::ptree tree = cm.getConfig(argc,argv);
	if(cm.isHelpMode()) return 0; // nothing more to do, exit
	// the GUI shows the reconstruction: it needs a TrackBuilder
	if(!tree.get<bool>("reconstruction.enabled", true)){
		std::cout<<"tpcGUI: reconstruction.enabled=false ignored"<<std::endl;
		tree.put("reconstruction.enabled", true);
	}

	ROOT::EnableThreadSafety();
	TApplication theApp("App", &argc, argv);

	MainFrame mainWindow(gClient->GetRoot(), 0, 0, tree);
	mainWindow.FixInitialWindowSize();

	theApp.Run();

	return 0;
}
