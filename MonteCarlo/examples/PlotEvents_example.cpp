// Draws the generator-level Track3D collections (TPCRecoData/RecoEvent, EventFileExporter output) together with the
// drift cage to Generated_wirePlotTrack3D.pdf and .C. Usage (ConfigManager options, see --help):
//   PlotEvents_example [config.json] --input.geometryFile <geometry.dat> --input.dataFile <file.root>
//                      [--input.readNEvents <N>]   (-1 = all events)
#include "TFile.h"
#include "TTree.h"
#include "TCanvas.h"
#include "TView.h"
#include "TPolyLine3D.h"
#include "TPCReco/GeometryTPC.h"
#include "TPCReco/Track3D.h"

#include "TPCReco/ConfigManager.h"
#include <algorithm>
#include <iostream>

void wirePlotDriftCage3D(std::unique_ptr<TCanvas> &outputCanvas, const std::shared_ptr<GeometryTPC>& aGeometry, bool simul_ext_trg_flag) {

    if(!outputCanvas) return;
    outputCanvas->cd();

    // make wire plot of drift cage in 3D
    TView *view=TView::CreateView(1);
    double xmin, xmax, ymin, ymax, zmin, zmax;
    std::tie(xmin, xmax, ymin, ymax, zmin, zmax)=aGeometry->rangeXYZ();

    if(simul_ext_trg_flag) {
        auto err=false;
        auto get_zmin=aGeometry->Timecell2pos(0, err);
        zmax=get_zmin+(zmax-zmin);
        zmin=get_zmin;
    }

    auto view_span=0.8*std::max(std::max(xmax-xmin, ymax-ymin), zmax-zmin);
    view->SetRange(0.5*(xmax+xmin)-0.5*view_span, 0.5*(ymax+ymin)-0.5*view_span, 0.5*(zmax+zmin)-0.5*view_span,
                   0.5*(xmax+xmin)+0.5*view_span, 0.5*(ymax+ymin)+0.5*view_span, 0.5*(zmax+zmin)+0.5*view_span);
    // plot active volume's faces
    TGraph gr=aGeometry->GetActiveAreaConvexHull();
    TPolyLine3D l(5*(gr.GetN()-1));
    for(auto iedge=0; iedge<gr.GetN()-1; iedge++) {
        l.SetPoint(iedge*5+0, gr.GetX()[iedge], gr.GetY()[iedge], zmin);
        l.SetPoint(iedge*5+1, gr.GetX()[iedge+1], gr.GetY()[iedge+1], zmin);
        l.SetPoint(iedge*5+2, gr.GetX()[iedge+1], gr.GetY()[iedge+1], zmax);
        l.SetPoint(iedge*5+3, gr.GetX()[iedge], gr.GetY()[iedge], zmax);
        l.SetPoint(iedge*5+4, gr.GetX()[iedge], gr.GetY()[iedge], zmin);
    }
    l.SetLineColor(kBlue);
    l.DrawClone();
    outputCanvas->Update();
    outputCanvas->Modified();
}

void wirePlotTrack3D(std::unique_ptr<TCanvas> &outputCanvas, Track3D *aTrack, Color_t color=kRed) {

    if(!outputCanvas || !aTrack) return;
    outputCanvas->cd();

    // make wire plot of track collection in 3D
    for(auto t : aTrack->getSegments()) {
        TPolyLine3D l(2);
        l.SetPoint(0, t.getStart().X(), t.getStart().Y(), t.getStart().Z());
        l.SetPoint(1, t.getEnd().X(), t.getEnd().Y(), t.getEnd().Z());
        l.SetLineColor(color);
        l.SetLineWidth(2);
        if(t.getLength()>1.0) l.DrawClone(); // skip tracks below 1mm
    }
}

int main(int argc, char** argv){
    ConfigManager cm;
    boost::property_tree::ptree myConfig = cm.getConfig(argc, argv);
    if(cm.isHelpMode()) return 0;

    const auto geometryFileName = myConfig.get<std::string>("input.geometryFile");
    const auto dataFileName = myConfig.get<std::string>("input.dataFile");
    if(geometryFileName.empty() || dataFileName.empty()){
        std::cerr<<"Give the geometry and the data file: "<<argv[0]
                 <<" --input.geometryFile <geometry.dat> --input.dataFile <file.root> [--input.readNEvents <N>]"<<std::endl;
        return -1;
    }

    auto geometry = std::make_shared<GeometryTPC>(geometryFileName.c_str());

    std::unique_ptr<TFile> dataFile{TFile::Open(dataFileName.c_str())};
    if(!dataFile){
        std::cerr<<"Error opening ROOT file: "<<dataFileName<<", quitting!"<<std::endl;
        return -1;
    }

    TTree* trackTree;
    dataFile->GetObject("TPCRecoData",trackTree);

    auto aTrack = new Track3D();
    TBranch *aBranch  = trackTree->GetBranch("RecoEvent");
    if(!aBranch) {
        std::cerr<<"ERROR: Cannot find 'RecoEvent' branch!"<<std::endl;
        return -1;
    }
    aBranch->SetAddress(&aTrack);

    auto c = std::make_unique<TCanvas>("c","all events",1000,1000);

    auto nEventsToDraw = trackTree->GetEntries();

    const Long64_t maxNevents = myConfig.get<int>("input.readNEvents");
    if(maxNevents >= 0) nEventsToDraw = std::min(nEventsToDraw, maxNevents);

    //draw detector:
    wirePlotDriftCage3D(c,geometry,true);

    for(Long64_t i=0;i<nEventsToDraw;i++){
        trackTree->GetEntry(i);
        wirePlotTrack3D(c,aTrack);
    }

    c->Print("Generated_wirePlotTrack3D.pdf");
    c->Print("Generated_wirePlotTrack3D.C");

}