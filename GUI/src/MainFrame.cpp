#include <cstdlib>
#include <iostream>
#include <fstream>
#include <iomanip>
#include <vector>

#include <TApplication.h>
#include "TPCReco/MainFrame.h"
#include "TPCReco/SelectionBox.h"
#include "TPCReco/MarkersManager.h"
#include "TPCReco/colorText.h"

#include <TSystem.h>
#include <TObjArray.h>

#ifdef __APPLE__
#include <objc/runtime.h>
#include <objc/message.h>
#endif
#include <TObjString.h>
#include <TStyle.h>
#include <TString.h>
#include <TFrame.h>
#include <TVirtualX.h>
#include <TImage.h>

#include <TH2D.h>
#include <TH3D.h>
#include <TLatex.h>
#include <TProfile.h>

#include "TPCReco/EventSourceFactory.h"

#include <TGButtonGroup.h>
#include <TGButton.h>
#include <TGMsgBox.h>
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
MainFrame::MainFrame(const TGWindow* p, UInt_t w, UInt_t h, const boost::property_tree::ptree& aConfig)
	: TGMainFrame(p, w, h) {

	myConfig = aConfig;
	// event list: read before the event source is made, as without input.dataFile the GRAW files of the
	// first listed event found in input.eventListDataPath are the input (as in tpcReco and tpcWebGUI)
	try { myEventLoop.init(myConfig, EventLoop::order_type::listed); }
	catch (const std::exception& e) {
		std::cerr << KRED << "tpcGUI: " << RST << e.what() << std::endl;
		exit(1);
	}
	myFileOutput = std::make_shared<FileOutput>(myConfig);

	fSelectionBox = 0;
	InitializeEventSource();
	InitializeWindows();

	std::string modeLabel = "NONE";
	if (myWorkMode == M_ONLINE_GRAW_MODE || myWorkMode == M_ONLINE_NGRAW_MODE) {
		modeLabel = "ONLINE";
	}
	else if (myWorkMode == M_OFFLINE_ROOT_MODE) {
		modeLabel = "OFFLINE from ROOT";
	}
	else if (myWorkMode == M_OFFLINE_MC_MODE) {
		modeLabel = "OFFLINE from Monte Carlo";
	}
	else if (myWorkMode == M_OFFLINE_GRAW_MODE || myWorkMode == M_OFFLINE_NGRAW_MODE) {
		modeLabel = "OFFLINE from GRAW";
	}
	fFileInfoFrame->updateModeLabel(modeLabel);

	Update();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
MainFrame::~MainFrame() {

	fileWatchThread.join();
	// Delete all created widgets.
	delete fMenuFile;
	delete fMenuHelp;
	delete fMenuBar;
	delete fMarkersManager;

	std::cout << KBLU << "MainFrame::~MainFrame" << RST
	          << " closing output file." << std::endl;
}
/////////////////////////////////////////////////////////
///////////////////////////////////////////////////////
void MainFrame::InitializeWindows() {


	bool isOnline = (myWorkMode == M_ONLINE_GRAW_MODE) || (myWorkMode == M_ONLINE_NGRAW_MODE);
	SetCleanup(kDeepCleanup);
	SetWMPosition(500, 0);
	SetWMSize(1300, 800);

	AddTopMenu();
	SetTheFrame();

	//Left column
	AddHistoCanvas();

    // Additional Canvas with 3D scene
	if(myConfig.get<bool>("display.develMode") && !isOnline) { // devel plots are disabled in ONLINE mode
		fWirePlotCanvas = std::make_unique<TCanvas>("fWirePlotCanvas", "3D detector", 400, 400);
		myHistoManager.createWirePlotDriftCage3D(fWirePlotCanvas);
	}

	///Middle column
	int attach = 0;
	attach = AddButtons(attach);
	attach = (isOnline ? attach : AddGoToEventDialog(attach)); // event jumping is disabled in ONLINE mode
	attach = (isOnline ? attach : AddGoToFileEntryDialog(attach)); // event jumping is disabled in ONLINE mode
	attach = (isOnline ? attach : AddEventTypeDialog(attach)); // event bits are disabled in ONLINE mode
	//Right column
	attach = 0;
	attach = AddFileInfoFrame(attach);
	attach = (isOnline ? attach : AddMarkersDialog(attach)); // manual RECO mode is disabled in ONLINE mode
	attach = (isOnline ? attach : AddRunConditionsDialog(attach)); // run conditions are not used in ONLINE mode
	AddLogos();
	/////////////
	MapSubwindows();
	Resize();
	MapWindow();
	SetWindowName("TPC GUI");

}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::FixInitialWindowSize() {
#ifdef __APPLE__
	// ROOT's Cocoa backend on macOS 26 maps this window 1 px wide and silently
	// drops TGFrame geometry calls on it, while an AppKit-level resize (e.g. the
	// Window->Zoom menu) repairs it. Set the NSWindow frame directly; ROOT then
	// receives the resize event and lays out the widgets normally.
	// plain void* instead of objc id/Class/SEL: those names clash with ROOT types
	struct CGRectL { double x, y, w, h; };
	using ObjPtr = void*;
	auto call = (ObjPtr(*)(ObjPtr, ObjPtr))objc_msgSend;
	ObjPtr app = call((ObjPtr)objc_getClass("NSApplication"),
	                  (ObjPtr)sel_registerName("sharedApplication"));
	ObjPtr windows = call(app, (ObjPtr)sel_registerName("windows"));
	auto count = ((unsigned long(*)(ObjPtr, ObjPtr))objc_msgSend)(
	                windows, (ObjPtr)sel_registerName("count"));
	for (unsigned long i = 0; i < count; ++i) {
		ObjPtr win = ((ObjPtr(*)(ObjPtr, ObjPtr, unsigned long))objc_msgSend)(
		                windows, (ObjPtr)sel_registerName("objectAtIndex:"), i);
		CGRectL frame = ((CGRectL(*)(ObjPtr, ObjPtr))objc_msgSend)(
		                win, (ObjPtr)sel_registerName("frame"));
		bool degenerate = frame.w < 100 && frame.h < 100;
		if (!degenerate) continue;
		CGRectL target = {300.0, 200.0, 1300.0, 800.0};
		((void(*)(ObjPtr, ObjPtr, CGRectL, bool))objc_msgSend)(
		                win, (ObjPtr)sel_registerName("setFrame:display:"), target, true);
	}
	RaiseWindow();
#endif
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::InitializeEventSource() {
	std::string dataFileName = myConfig.get<std::string>("input.dataFile");
	myEventSource = EventSourceFactory::makeEventSourceObject(myConfig);

	event_type eventSourceType = myConfig.get<event_type>("transient.eventType");
	bool onlineFlag = myConfig.get<bool>("transient.onlineFlag");

	if (onlineFlag) {
		fileWatchThread = std::thread(&DirectoryWatch::watch, &myDirWatch, dataFileName);
		int updateInterval = myConfig.get<int>("online.updateInterval");
		myDirWatch.setUpdateInterval(updateInterval);
		myDirWatch.Connect("Message(const char *)", "MainFrame", this, "ProcessMessage(const char *)");
	}

	if (eventSourceType == event_type::EventSourceROOT) {
		myWorkMode = M_OFFLINE_ROOT_MODE;
	}
	else if (eventSourceType == event_type::EventSourceMC) {
		myWorkMode = M_OFFLINE_MC_MODE;
}
	else if (eventSourceType == event_type::EventSourceGRAW) {
		myWorkMode = (onlineFlag ? M_ONLINE_GRAW_MODE : M_OFFLINE_GRAW_MODE);
	}
	else if (eventSourceType == event_type::EventSourceMultiGRAW) {
		myWorkMode = (onlineFlag ? M_ONLINE_NGRAW_MODE : M_OFFLINE_NGRAW_MODE);
	}
	else {
		std::cerr << "Unknown event source type: " << eventSourceType << std::endl;
		exit(1);
	}
	
	myEventSource->loadFileEntry(0);
	if (myEventLoop.isList()) {
		if (myWorkMode != M_OFFLINE_GRAW_MODE && myWorkMode != M_OFFLINE_NGRAW_MODE) {
			std::cerr << KRED << "tpcGUI: " << RST << "input.eventList: only for GRAW input (OFFLINE)" << std::endl;
			exit(1);
		}
		LoadListedEvent(0);
	}
	myHistoManager.setConfig(myConfig);
	myHistoManager.setGeometry(myEventSource->getGeometry());
	myHistoManager.setTkBuilder(myEventSource->getTrackBuilder());
	myHistoManager.setEvent(myEventSource->getCurrentEvent());
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::AddTopMenu() {

	TGLayoutHints* menuBarItemLayout = new TGLayoutHints(kLHintsTop | kLHintsLeft, 0, 4, 0, 0);
	TGLayoutHints* menuBarHelpLayout = new TGLayoutHints(kLHintsTop | kLHintsRight);

	fMenuFile = new TGPopupMenu(fClient->GetRoot());
	if (myWorkMode != M_ONLINE_GRAW_MODE && myWorkMode != M_ONLINE_NGRAW_MODE) fMenuFile->AddEntry("&Open...", M_FILE_OPEN);
	//fMenuFile->AddEntry("S&ave as...", M_FILE_SAVEAS);
	fMenuFile->AddSeparator();
	fMenuFile->AddEntry("E&xit", M_FILE_EXIT);
	fMenuFile->Connect("Activated(Int_t)", "MainFrame", this, "HandleMenu(Int_t)");

	fMenuHelp = new TGPopupMenu(fClient->GetRoot());
	fMenuHelp->AddEntry("&Contents", M_HELP_CONTENTS);
	fMenuHelp->AddEntry("&Search...", M_HELP_SEARCH);
	fMenuHelp->AddSeparator();
	fMenuHelp->AddEntry("&About", M_HELP_ABOUT);
	fMenuHelp->Connect("Activated(Int_t)", "MainFrame", this, "HandleMenu(Int_t)");

	fMenuBar = new TGMenuBar(this, 1, 1, kHorizontalFrame);
	fMenuBar->AddPopup("&File", fMenuFile, menuBarItemLayout);
	fMenuBar->AddPopup("&Help", fMenuHelp, menuBarHelpLayout);
	AddFrame(fMenuBar, new TGLayoutHints(kLHintsExpandX, 0, 0, 1, 0));
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::SetTheFrame() {

	int nRows = 20, nColumns = 12;
	fFrame = new TGCompositeFrame(this, 400, 400, kSunkenFrame);
	TGTableLayout* tlo = new TGTableLayout(fFrame, nRows, nColumns, 1);
	fFrame->SetLayoutManager(tlo);
	fFrameLayout = new TGLayoutHints(kLHintsTop | kLHintsLeft |
		kLHintsExpandX | kLHintsExpandY);
	AddFrame(fFrame, fFrameLayout);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::AddHistoCanvas() {

	gStyle->SetOptStat(0);
	gStyle->SetPalette(57);
	gStyle->SetPadLeftMargin(0.15);
	gStyle->SetPadRightMargin(0.15);

	embeddedCanvas = new TRootEmbeddedCanvas("embeddedCanvas", fFrame, 1000, 1000);
	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	int nRows = aLayout->fNrows;
	int nColumns = aLayout->fNcols;

	UInt_t attach_left = 0, attach_right = 0.7 * nColumns;
	UInt_t attach_top = 0, attach_bottom = nRows;
	fTCanvasLayout = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom,
		kLHintsFillX | kLHintsFillY);
	fFrame->AddFrame(embeddedCanvas, fTCanvasLayout);
	fMainCanvas = embeddedCanvas->GetCanvas();
	fMainCanvas->SetTitle("Reco Histograms");
	fMainCanvas->SetName("Histograms");
	fMainCanvas->MoveOpaque(kFALSE);
	fMainCanvas->Divide(2, 2, 0.02, 0.02);

	ClearCanvases();

}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int MainFrame::AddButtons(int attach) {

	std::vector<std::string> button_names = { "Next event", "Previous event", "Reset event" , "Exit" };
	std::vector<std::string> button_tooltips = { "Load the next event.",
							"Load the previous event.",
							"Reload the current event, and reset all settings.",
							"Close the application" };
	std::vector<unsigned int> button_id = { M_NEXT_EVENT, M_PREVIOUS_EVENT,  M_RESET_EVENT, M_FILE_EXIT };

	if (myWorkMode == M_ONLINE_GRAW_MODE || myWorkMode == M_ONLINE_NGRAW_MODE) {
		button_names.insert(--button_names.end(), "Reset rate");
		button_tooltips.insert(--button_tooltips.end(), "Clear rate graph");
		button_id.insert(--button_id.end(), M_RESET_RATE);
	}

	ULong_t aColor = TColor::RGB2Pixel(195, 195, 250);

	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	int nColumns = aLayout->fNcols;
	UInt_t attach_left = 0.7 * nColumns;
	UInt_t attach_right = attach_left + 1;
	UInt_t attach_top = attach;
	UInt_t attach_bottom = 1;

	for (unsigned int iButton = 0; iButton < button_names.size(); ++iButton) {
		TGTextButton* aButton = new TGTextButton(fFrame,
			button_names[iButton].c_str(),
			button_id[iButton]);
		TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom,
			kLHintsFillX | kLHintsFillY);

		fFrame->AddFrame(aButton, tloh);
		aButton->Connect("Clicked()", "MainFrame", this, "DoButton()");
		aButton->SetToolTipText(button_tooltips[iButton].c_str());
		aButton->ChangeBackground(aColor);
		++attach_top;
		++attach_bottom;
		if ((button_id[iButton] == M_PREVIOUS_EVENT && // disable PREVIOUS button in MC random event generation mode
		     myWorkMode == M_OFFLINE_MC_MODE)) {
		  aButton->SetState(kButtonUp, true);
		  aButton->SetState(kButtonDisabled);
		}
		if ((button_id[iButton] != M_FILE_EXIT && // disable all but EXIT button in ONLINE mode
		     (myWorkMode == M_ONLINE_GRAW_MODE ||
		      myWorkMode == M_ONLINE_NGRAW_MODE))) {
		  aButton->SetState(kButtonUp, true);
		  aButton->SetState(kButtonDisabled);
		}
	}

	std::vector<std::string> checkbox_names = { "Set Z logscale", "Set auto zoom", "Set manual reco", "Display rate" };
	std::vector<std::string> checkbox_tooltips = { "Enables the logscale on Z axis",
						  "Enables automatic zoom in on region with deposits",
						  "Enables manual track reconstruction mode", "Display event rate plot" };
	std::vector<std::string> checkbox_config = { "zLogScale", "autoZoom", "recoMode", "rate" };
	std::vector<unsigned int> checkbox_id = { M_TOGGLE_LOGSCALE, M_TOGGLE_AUTOZOOM, M_TOGGLE_RECOMODE, M_TOGGLE_RATE };

	auto displayConfig = myConfig.find("display");
	auto pedestalSubtractedFlag = myConfig.get<bool>("pedestal.remove");
	for (unsigned int iCheckbox = 0; iCheckbox < checkbox_names.size(); ++iCheckbox) {
		TGCheckButton* aCheckbox = new TGCheckButton(fFrame,
			checkbox_names[iCheckbox].c_str(),
			checkbox_id[iCheckbox]);
		TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom,
			kLHintsFillX | kLHintsFillY);
		fFrame->AddFrame(aCheckbox, tloh);
		aCheckbox->Connect("Clicked()", "MainFrame", this, "DoButton()");
		aCheckbox->SetToolTipText(checkbox_tooltips[iCheckbox].c_str());
		if (checkbox_id[iCheckbox] == M_TOGGLE_RECOMODE) fRecoModeCheckbox = aCheckbox;
		++attach_top;
		++attach_bottom;
		if (displayConfig != myConfig.not_found() && displayConfig->second.get(checkbox_config[iCheckbox], false)) {
			aCheckbox->SetState(kButtonDown, true);
		}
		if (checkbox_id[iCheckbox] == M_TOGGLE_RECOMODE && // disable RECO mode in ONLINE mode
		    (myWorkMode == M_ONLINE_GRAW_MODE ||           // and in OFFLINE mode when pedestals are not subtracted
		     myWorkMode == M_ONLINE_NGRAW_MODE ||
		     (!pedestalSubtractedFlag &&
		      (myWorkMode == M_OFFLINE_GRAW_MODE ||
		       myWorkMode == M_OFFLINE_NGRAW_MODE  )))) {
			aCheckbox->SetState(kButtonUp, true);
			aCheckbox->SetState(kButtonDisabled);
		}
		if (checkbox_id[iCheckbox] == M_TOGGLE_RATE && // disable online RATE plot in OFFLINE mode
		    (myWorkMode == M_OFFLINE_GRAW_MODE ||
		     myWorkMode == M_OFFLINE_NGRAW_MODE ||
		     myWorkMode == M_OFFLINE_ROOT_MODE ||
		     myWorkMode == M_OFFLINE_MC_MODE)) {
			aCheckbox->SetState(kButtonUp, true);
			aCheckbox->SetState(kButtonDisabled);
		}
	}
	return attach_bottom;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int MainFrame::AddGoToEventDialog(int attach) {

	fGframe = new TGGroupFrame(this, "Go to event id.");
	fEventIdEntry = new TGNumberEntryField(fGframe, M_GOTO_EVENT, 0,
		TGNumberFormat::kNESInteger,
		TGNumberFormat::kNEANonNegative,
		TGNumberFormat::kNELNoLimits);
	fEventIdEntry->Connect("ReturnPressed()", "MainFrame", this, "DoButton()");
	fEventIdEntry->SetToolTipText("Jump to given event id.");

	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	int nColumns = aLayout->fNcols;
	int nRows = aLayout->fNrows;

	UInt_t attach_left = 0.7 * nColumns;
	UInt_t attach_right = attach_left + 1;
	UInt_t attach_top = attach;
	UInt_t attach_bottom = attach_top + nRows * 0.08;
	TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom,
		kLHintsFillX | kLHintsFillY,
		0, 0, 5, 2);
	fFrame->AddFrame(fGframe, tloh);
	fGframe->AddFrame(fEventIdEntry, new TGLayoutHints(kLHintsExpandX, 0, 0, 0, 0));

	return attach_bottom;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int MainFrame::AddGoToFileEntryDialog(int attach) {

	fGframe = new TGGroupFrame(this, "Go to frame.");
	fFileEntryEntry = new TGNumberEntryField(fGframe, M_GOTO_ENTRY, 0,
		TGNumberFormat::kNESInteger,
		TGNumberFormat::kNEANonNegative,
		TGNumberFormat::kNELNoLimits);
	fFileEntryEntry->Connect("ReturnPressed()", "MainFrame", this, "DoButton()");
	fFileEntryEntry->SetToolTipText("Jump to given event id.");

	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	int nColumns = aLayout->fNcols;
	int nRows = aLayout->fNrows;

	UInt_t attach_left = 0.7 * nColumns;
	UInt_t attach_right = attach_left + 1;
	UInt_t attach_top = attach;
	UInt_t attach_bottom = attach_top + nRows * 0.08;
	TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom,
		kLHintsFillX | kLHintsFillY,
		0, 0, 5, 2);
	fFrame->AddFrame(fGframe, tloh);
	fGframe->AddFrame(fFileEntryEntry, new TGLayoutHints(kLHintsExpandX, 0, 0, 0, 0));

	return attach_bottom;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int MainFrame::AddFileInfoFrame(int attach) {

	fFileInfoFrame = new FileInfoFrame(fFrame, this);

	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	//int nRows = aLayout->fNrows;
	int nColumns = aLayout->fNcols;
	UInt_t attach_left = nColumns * 0.7 + 1;
	UInt_t attach_right = nColumns;
	UInt_t attach_top = attach;
	UInt_t attach_bottom = attach_top + 8;
	TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom,
		kLHintsShrinkX | kLHintsShrinkY |
		kLHintsFillX | kLHintsFillY);
	fFileInfoFrame->initialize();
	fFrame->AddFrame(fFileInfoFrame, tloh);
	return attach_bottom;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int MainFrame::AddEventTypeDialog(int attach) {

	eventTypeButtonGroup = new TGButtonGroup(fFrame,
		10, 1, 1.0, 1.0,
		"Event type");
	eventTypeButtonGroup->SetExclusive(kFALSE);
	std::vector<TGCheckButton*> buttonsContainer;
	buttonsContainer.push_back(new TGCheckButton(eventTypeButtonGroup, new TGHotString("Noise")));
	buttonsContainer.push_back(new TGCheckButton(eventTypeButtonGroup, new TGHotString("Multi-vertex")));
	buttonsContainer.push_back(new TGCheckButton(eventTypeButtonGroup, new TGHotString("Fractured track")));
	buttonsContainer.push_back(new TGCheckButton(eventTypeButtonGroup, new TGHotString("Pretty event")));
	buttonsContainer.push_back(new TGCheckButton(eventTypeButtonGroup, new TGHotString("Weird event")));
	buttonsContainer.push_back(new TGCheckButton(eventTypeButtonGroup, new TGHotString("Spare cat. 1")));
	buttonsContainer.push_back(new TGCheckButton(eventTypeButtonGroup, new TGHotString("Spare cat. 2")));
	buttonsContainer.push_back(new TGCheckButton(eventTypeButtonGroup, new TGHotString("Spare cat. 3")));
	if (myWorkMode == M_ONLINE_GRAW_MODE || // disable setting event type bits in ONLINE mode
	    myWorkMode == M_ONLINE_NGRAW_MODE) {
	  for (auto &item : buttonsContainer) {
	    item->SetState(kButtonDisabled);
	  }
	}

	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	int nColumns = aLayout->fNcols;
	int nRows = aLayout->fNrows;

	UInt_t attach_left = nColumns * 0.7;
	UInt_t attach_right = attach_left + 1;
	UInt_t attach_top = attach;
	UInt_t attach_bottom = attach_top + nRows * 0.25;
	TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom,
		kLHintsShrinkX | kLHintsShrinkY |
		kLHintsFillX | kLHintsFillY);
	fFrame->AddFrame(eventTypeButtonGroup, tloh);
	return attach_bottom;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int MainFrame::AddMarkersDialog(int attach) {

	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	int nColumns = aLayout->fNcols;
	int nRows = aLayout->fNrows;
	UInt_t attach_left = nColumns * 0.7 + 1;
	UInt_t attach_right = nColumns;
	UInt_t attach_top = attach;
	UInt_t attach_bottom = attach_top + nRows * 0.1;

	fMarkersManager = new MarkersManager(fFrame, this);
	fMarkersManager->setGeometry(myEventSource->getGeometry());
	fMarkersManager->Connect("sendSegmentsData(std::vector<double> *)", "MainFrame",
		this, "processSegmentData(std::vector<double> *)");
	fMarkersManager->Connect("HandleButton(Long_t)", "MainFrame",
		this, "ProcessMessage(Long_t)");

	TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right,
		attach_top, attach_bottom,
		kLHintsExpandX | kLHintsExpandY |
		kLHintsShrinkX | kLHintsShrinkY |
		kLHintsFillX | kLHintsFillY);
	fFrame->AddFrame(fMarkersManager, tloh);
	fMainCanvas->Connect("ProcessedEvent(Int_t,Int_t,Int_t,TObject*)",
		"MarkersManager", fMarkersManager,
		"HandleMarkerPosition(Int_t,Int_t,Int_t,TObject*)");
	return attach_bottom;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
int MainFrame::AddRunConditionsDialog(int attach) {

	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	int nColumns = aLayout->fNcols;
	int nRows = aLayout->fNrows;
	UInt_t attach_left = nColumns * 0.7 + 1;
	UInt_t attach_right = nColumns;
	UInt_t attach_top = attach;
	UInt_t attach_bottom = attach_top + nRows * 0.2;

	if (myWorkMode == M_ONLINE_GRAW_MODE || myWorkMode == M_ONLINE_NGRAW_MODE) {
	        std::cout << "RunConditionsDialog is disabled in ONLINE mode." << _endl_;
		return attach_bottom;
	}
	fRunConditionsDialog = new RunConditionsDialog(fFrame, this);
	fRunConditionsDialog->Connect("updateRunConditions(std::vector<double>*)", "MainFrame",
		this, "updateRunConditions(std::vector<double>*)");
	if (myEventSource && myEventSource->getGeometry()) {
	        fRunConditionsDialog->initialize(myEventSource->getGeometry()->getRunConditions());
	}
	else {
		std::cout << KRED << "ERROR " << RST << "Geometry not available for RunConditionsDialog.";
		std::cout << " Dialog not added." << _endl_;
		return attach_bottom;
	}
	TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right,
		attach_top, attach_bottom,
		kLHintsExpandX | kLHintsExpandY |
		kLHintsShrinkX | kLHintsShrinkY |
		kLHintsFillX | kLHintsFillY);
	fFrame->AddFrame(fRunConditionsDialog, tloh);
	return attach_bottom;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::AddLogos() {

	std::string filePath = myConfig.get<std::string>("input.resourcesPath") + "/FUW_znak.png";
	TImage* img = TImage::Open(filePath.c_str());
	if (!img || !img->IsValid()) { delete img; return; }

	double ratio = double(img->GetWidth()) / img->GetHeight();
	double height = 80;
	double width = ratio * height;
	img->Scale(width, height);
	///FIXME clean up the ipic at the application closure.
	const TGPicture* ipic = (TGPicture*)gClient->GetPicturePool()->GetPicture("FUW_znak", img->GetPixmap(), img->GetMask());
	delete img;
	TGIcon* icon = new TGIcon(fFrame, ipic, width, height);

	TGTableLayout* aLayout = (TGTableLayout*)fFrame->GetLayoutManager();
	int nColumns = aLayout->fNcols;
	int nRows = aLayout->fNrows;
	UInt_t attach_left = nColumns * 0.7 + 1;
	UInt_t attach_right = attach_left + 1;
	UInt_t attach_top = nRows * 0.9;
	UInt_t attach_bottom = nRows;

	TGTableLayoutHints* tloh = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom);
	fFrame->AddFrame(icon, tloh);

	filePath = myConfig.get<std::string>("input.resourcesPath") + "/ELITEPC_znak.png";
	img = TImage::Open(filePath.c_str());
	if (!img || !img->IsValid()) { delete img; return; }
	ratio = double(img->GetWidth()) / img->GetHeight();
	height = 100;
	width = ratio * height;
	img->Scale(width, height);
	///FIXME clean up the ipic at the application closure.
	ipic = (TGPicture*)gClient->GetPicturePool()->GetPicture("ELITEPC_znak", img->GetPixmap(), img->GetMask());
	delete img;
	icon = new TGIcon(fFrame, ipic, width, height);

	attach_left = attach_right + 1;
	attach_right = nColumns;
	tloh = new TGTableLayoutHints(attach_left, attach_right, attach_top, attach_bottom, 0, 0, 0, -20);
	fFrame->AddFrame(icon, tloh);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::CloseWindow() {
	// window manager close button: same warning as the Exit button
	if (!isExitConfirmed && !ConfirmClickedTrack(ClickedTrackAction::leave)) return;
	myFileOutput.reset(); // close the output file also when the window is closed by the window manager
	myHistoManager.~HistoManager();
	if(myEventSource) myEventSource.get()->~EventSourceBase(); // to properly close output ROOT file created by EventFileExporter MC module of EventSourceMC
	gApplication->Terminate(0);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::ClearCanvases() {

	myHistoManager.clearCanvas(fMainCanvas, isLogScaleOn);
	myHistoManager.clearCanvas(fRawHistosCanvas, isLogScaleOn);
	myHistoManager.clearCanvas(fTechHistosCanvas, isLogScaleOn);
	myHistoManager.clearObjects();

}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::LoadListedEvent(long position) {

	if (position < 0 || position >= (long)myEventLoop.size()) {
		std::cout << KBLU << "tpcGUI: " << RST << (position < 0 ? "first" : "last") << " event of the event list" << std::endl;
		return;
	}
	const std::string error = myEventLoop.load(*myEventSource, position);
	if (error.size()) std::cerr << KRED << "tpcGUI: " << RST << error << std::endl;
	const ListedEvent& aEvent = myEventLoop.event(position);
	std::cout << KBLU << "tpcGUI: event list " << RST << position + 1 << KBLU << " / " << RST << myEventLoop.size()
		<< KBLU << ": run " << RST << aEvent.runId << KBLU << " event " << RST << aEvent.eventId << std::endl;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::Update() {

	if (isNewEvent) isManualTrackUnsaved = false;
	// fMarkersManager is not created in ONLINE mode, so it must not gate the update
	if (!myEventSource || !myEventSource->numberOfEvents() || !fFileInfoFrame) {
		return;
	}
	// events rejected by the event filter are not reconstructed when loaded (EventSourceBase::fillEventTPC):
	// reconstruct the shown event here, otherwise the TrackBuilder still holds the previous event's track
	// (done once per event, a manually fitted track is not replaced)
	myEventSource->getRecoEvent();
	fFileInfoFrame->updateFileName(myEventSource->getCurrentPath());
	fFileInfoFrame->updateEventNumbers(myEventSource->numberOfEvents(),
									   myEventSource->currentEventId(),
									   myEventSource->currentEntryNumber());
	if(isGeometryChanged) {
	  myHistoManager.setGeometry(myEventSource->getGeometry());
	  if (fMarkersManager) fMarkersManager->setGeometry(myEventSource->getGeometry());
	  isGeometryChanged = false;
	}
	if (fMarkersManager) {
	  fMarkersManager->reset();
	  fMarkersManager->setEnabled(isRecoModeOn);
	}
	ClearCanvases();
	
	if (isRecoModeOn) myHistoManager.drawRecoHistos(fMainCanvas);
	else if(myConfig.get<bool>("display.develMode")) myHistoManager.drawDevelHistos(fMainCanvas);
	else if(myConfig.get<bool>("display.technicalMode")) myHistoManager.drawTechnicalHistos(fMainCanvas, myEventSource->getGeometry()->GetAgetNchips());
	else myHistoManager.drawRawHistos(fMainCanvas, isRateDisplayOn);

	// 3D view: automatic reco track in devel mode; in manual RECO mode the track
	// is drawn after "Fit segments" (processSegmentData())
	Update3DView(!isRecoModeOn);

	// Automatic output: once per loaded event, not on every redraw.
	// In manual RECO mode the event is written on "Next event" with the clicked track instead.
	if (myFileOutput && isNewEvent && !isRecoModeOn) myFileOutput->update(myEventSource);
	isNewEvent = false;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::processSegmentData(std::vector<double>* segmentsXY) {

	myHistoManager.drawRecoFromMarkers(fMainCanvas, segmentsXY);
	isManualTrackUnsaved = true;
	Update3DView(true);
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
bool MainFrame::ConfirmClickedTrack(ClickedTrackAction action) {

	if (!isRecoModeOn) return true;
	bool pendingPoints = fMarkersManager && fMarkersManager->hasClickedPoints();
	const std::string unsavedTrack = "The clicked track of this event has not been saved yet:\n"
		"it is written to the output file only with \"Next event\".";
	const std::string notFitted = "Clicked points/segments have not been fitted yet (\"Fit segments\").";
	std::string message;
	if (action == ClickedTrackAction::leave) {
		if (isManualTrackUnsaved) message += unsavedTrack + "\n\n";
		if (pendingPoints) message += notFitted + "\nThey will be lost.\n\n";
		if (message.size()) message += "Leave this event anyway?";
	}
	else if (action == ClickedTrackAction::next && pendingPoints) {
		message = notFitted + "\nThey are not saved: the " +
			std::string(isManualTrackUnsaved ? "previously fitted track" : "automatic reconstruction") +
			" is written instead.\n\nGo to the next event anyway?";
	}
	else if (action == ClickedTrackAction::reset && pendingPoints) {
		message = notFitted + "\nReset clears them.\n\nReset anyway?";
	}
	if (message.empty()) return true;
	Int_t answer = kMBNo;
	new TGMsgBox(gClient->GetRoot(), this, "Unsaved clicked track", message.c_str(),
	             kMBIconExclamation, kMBYes | kMBNo, &answer); // modal
	return answer == kMBYes;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::Update3DView(bool drawTrack) {

	// The "3D detector" canvas exists in devel mode only. When its window is closed
	// ROOT keeps the TCanvas but removes its implementation (and the drift cage view).
	if (!fWirePlotCanvas || !fWirePlotCanvas->GetCanvasImp()) return;
	// Restore the previous gPad afterwards. Do NOT leave the whole main canvas as gPad:
	// anything drawn later without an explicit pad (e.g. TH1::Draw without "same")
	// would Clear() it and delete its four sub-pads.
	TVirtualPad* padSave = gPad;
	if (drawTrack) myHistoManager.drawTrack3D(fWirePlotCanvas.get());
	else { // repaint to remove the track deleted in ClearCanvases()
		fWirePlotCanvas->Modified();
		fWirePlotCanvas->Update();
	}
	if (padSave) padSave->cd();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
unsigned long MainFrame::UpdateEventLog() {

	int index = myEventSource->getCurrentPath().find_last_of("/");
	int pathLength = myEventSource->getCurrentPath().size();
	std::string logFileName = myEventSource->getCurrentPath().substr(index + 1, pathLength);
	logFileName += ".log";
	std::fstream out(logFileName);

	///Log header
	if (!out.is_open()) {
		out.open(logFileName, std::ofstream::app);
		out << "Event type bits:" << _endl_;
		for (int iButton = 1; iButton <= eventTypeButtonGroup->GetCount(); ++iButton) {
			TGTextButton* aButton = (TGTextButton*)eventTypeButtonGroup->GetButton(iButton);
			if (!aButton) {
				std::cerr << __FUNCTION__ << " Coversion to TGTextButton failed!" << _endl_;
				continue;
			}
			out << iButton - 1 << " - " << aButton->GetString() << _endl_;
		}
		out << "\n";
		out << "Event Id \t entry number \t Event type" << _endl_;
	}
	/////
	out.close();
	out.open(logFileName, std::ofstream::app);

	if (!eventTypeButtonGroup) {
		std::cerr << "eventTypeButtonGroup not initialised!";
		return 0;
	}

	out << myEventSource->currentEventId() << " \t\t "
		<< myEventSource->currentEntryNumber() << " \t\t ";

	std::bitset<64> eventType;
	for (int iButton = 1; iButton <= eventTypeButtonGroup->GetCount(); ++iButton) {
		eventType.set(iButton - 1, eventTypeButtonGroup->GetButton(iButton)->IsOn());
		eventTypeButtonGroup->GetButton(iButton)->SetOn(kFALSE);
	}
	out << eventType.to_ulong() << _endl_;
	out.close();
	return eventType.to_ulong();
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::updateRunConditions(std::vector<double>* runParams) {

	if (!runParams || !myEventSource ||
		!myEventSource->getGeometry() ||
		runParams->size() < 3) return;
	isGeometryChanged = (myEventSource->getGeometry()->GetDriftVelocity()!=runParams->at(0)) ||
	                    (myEventSource->getGeometry()->GetSamplingRate()!=runParams->at(1)) ||
	                    (myEventSource->getGeometry()->GetTriggerDelay()!=runParams->at(2));
	myEventSource->getGeometry()->setDriftVelocity(runParams->at(0));
	myEventSource->getGeometry()->setSamplingRate(runParams->at(1));
	myEventSource->getGeometry()->setTriggerDelay(runParams->at(2));
	std::cout << myEventSource->getGeometry()->getRunConditions() << _endl_;
	//if (isRecoModeOn) {
        if(isGeometryChanged) { std::cout << "CHANGED" << _endl_;
	        ClearCanvases();
		Update();
	}
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
Bool_t MainFrame::ProcessMessage(Long_t msg, Long_t parm1, Long_t) {

	return kTRUE;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
Bool_t MainFrame::ProcessMessage() {

	return kTRUE;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
Bool_t MainFrame::ProcessMessage(Long_t msg) {

	switch (msg) {
	case M_CLEAR_TRACKS:
	{
		myHistoManager.clearTracks();
		fMainCanvas->Update();
	}
	break;
	case M_FIT_SEGMENT:
	{
		// the fitted track has just been drawn by processSegmentData(); keep it visible
		fMainCanvas->Update();
	}
	break;

	case M_DATA_FILE_UPDATED:
	{
	}
	break;
	}
	return kTRUE;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
Bool_t MainFrame::ProcessMessage(const char* msg) {

#ifdef DEBUG
	std::cout << __FUNCTION__ << " msg: " << msg << _endl_;
#endif
	myMutex.lock();
	myEventSource->loadDataFile(std::string(msg));
	myEventSource->getLastEvent();
	isNewEvent = true;
	Update();
	myMutex.unlock();
	return kTRUE;
}
/////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::HandleMenu(Int_t id) {

	const char* filetypes[] = { "ROOT files",    "*.root",
				   0,               0 };

	if (myWorkMode == M_OFFLINE_GRAW_MODE || myWorkMode == M_OFFLINE_NGRAW_MODE) {
		filetypes[0] = "GRAW files";
		filetypes[1] = "*.graw";
	}

	switch (id) {
	case M_FILE_OPEN:
	{
		if (!ConfirmClickedTrack(ClickedTrackAction::leave)) return;
		// initialising with directory of previously opened file
		// this is very naive and risky implementation of extracting dir from path
		// but we don't have std::filesystem c++17 and ROOT 6.08 doesn't have TSystem::GetDirName
		// this will cause problem if we add changing directories in ONLINE mode 
		auto currentFilePath = myEventSource->getCurrentPath();
		auto dirPath = currentFilePath.substr(0, currentFilePath.find_last_of('/'));
		TGFileInfo fi;
		fi.fFileTypes = filetypes;
		fi.fIniDir = StrDup(dirPath.c_str());
		//
		std::string oldDirectory = gSystem->GetWorkingDirectory();
		new TGFileDialog(gClient->GetRoot(), this, kFDOpen, &fi);
		gSystem->cd(oldDirectory.c_str()); // TGFileDialog changes the working directory, also on Cancel
		std::string fileName;
		if (fi.fFilename) fileName.append(fi.fFilename);
		else return;
		myEventSource->loadDataFile(fileName);
		myEventSource->loadFileEntry(0);
		if (myEventLoop.isList()) std::cout << KBLU << "tpcGUI: " << RST << "event list left, the arrows step through the file" << std::endl;
		myEventLoop.clear(); // the arrows step through the opened file
		isNewEvent = true;
		Update();
	}
	break;

	case M_FILE_SAVEAS:
	{
		TGFileInfo fi;
		fi.fFileTypes = filetypes;
		fi.fIniDir = StrDup(".");
		fi.fFilename = StrDup("selections.dat");
		new TGFileDialog(gClient->GetRoot(), this, kFDSave, &fi);
		std::string fileName;
		if (fi.fFilename) fileName.append(fi.fFilename);
	}
	break;

	case M_NEXT_EVENT:
	{
		if (!ConfirmClickedTrack(ClickedTrackAction::next)) return;
		unsigned long eventType = UpdateEventLog();
		if (isRecoModeOn && myFileOutput) {
			eventraw::EventInfo aEventInfo = myEventSource->getCurrentEvent()->GetEventInfo();
			aEventInfo.SetEventType(eventType);
			myFileOutput->update(myEventSource, aEventInfo, myHistoManager.getTrack3D());
		}
		if (myEventLoop.isList()) LoadListedEvent(myEventLoop.position() + 1);
		else myEventSource->getNextEventLoop();
		isNewEvent = true;
		Update();
	}
	break;
	case M_PREVIOUS_EVENT:
	{
		if (!ConfirmClickedTrack(ClickedTrackAction::leave)) return;
		UpdateEventLog();
		if (myEventLoop.isList()) LoadListedEvent(myEventLoop.position() - 1);
		else myEventSource->getPreviousEventLoop();
		isNewEvent = true;
		Update();
	}
	break;
	case M_RESET_EVENT:
	{
		if (!ConfirmClickedTrack(ClickedTrackAction::reset)) return;
		Update();
	}
	break;
	case M_RESET_RATE:
	{
		myHistoManager.resetEventRateGraph();
		Update();
	}
	break;
	case M_TOGGLE_AUTOZOOM:
	{
		myHistoManager.toggleAutozoom();
		Update();
	}
	break;
	case M_TOGGLE_LOGSCALE:
	{
		isLogScaleOn = !isLogScaleOn;
		Update();
	}
	break;
	case M_TOGGLE_RECOMODE:
	{
		// switching the manual reconstruction off: the clicked track would not be written on "Next"
		if (isRecoModeOn && !ConfirmClickedTrack(ClickedTrackAction::leave)) {
			if (fRecoModeCheckbox) fRecoModeCheckbox->SetState(kButtonDown, kFALSE); // undo the click
			return;
		}
		isRecoModeOn = !isRecoModeOn;
		Update();
	}
	break;
	case M_TOGGLE_RATE:
	{
		isRateDisplayOn = !isRateDisplayOn;
		Update();
	}
	break;
	case M_GOTO_EVENT:
	{
		if (!ConfirmClickedTrack(ClickedTrackAction::leave)) return;
		int eventId = fEventIdEntry->GetIntNumber();
		myEventSource->loadEventId(eventId);
		isNewEvent = true;
		Update();
	}
	break;
	case M_GOTO_ENTRY:
	{
		if (!ConfirmClickedTrack(ClickedTrackAction::leave)) return;
		int fileEntry = fFileEntryEntry->GetIntNumber();
		myEventSource->loadFileEntry(fileEntry);
		isNewEvent = true;
		Update();
	}
	break;
	case M_DIR_WATCH:
	{
		Update();
	}
	break;
	case M_FILE_EXIT:
	{
		if (!ConfirmClickedTrack(ClickedTrackAction::leave)) return;
		isExitConfirmed = true;
		//CloseWindow() does not call MainFrame::~MainFrame() and exicts abruptly
		//so we need to reset the event source and file output stream
		myEventSource.reset();
		myFileOutput.reset();
		CloseWindow();   // terminate theApp no need to use SendCloseMessage()
	}
	break;
	}
}
////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
void MainFrame::DoButton() {
	TGButton* button = (TGButton*)gTQSender;
	UInt_t button_id = button->WidgetId();
	HandleMenu(button_id);
}
////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////
