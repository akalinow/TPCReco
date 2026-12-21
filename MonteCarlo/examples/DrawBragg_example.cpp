// Draws dE/dx (Bragg) curves of the simulated tracks of a ROOT file with SimEvent (EventFileExporter output) to
// bragg.pdf, with the reference curve of a 3 MeV alpha particle. Usage (ConfigManager options, see --help):
//   DrawBragg_example [config.json] --input.dataFile <SimEvent ROOT file> [--input.readNEvents <N>]
// readNEvents: number of events with individual curves (-1 = all); the gas of the reference curve is CO2 at
// conditions.pressure [mbar] and conditions.temperature [K].
#include "TPCReco/SimEvent.h"
#include "TPCReco/ConfigManager.h"
#include "TPCReco/colorText.h"
#include "TTree.h"
#include "TFile.h"
#include "TCanvas.h"
#include <iostream>
#include "TH1D.h"
#include "TH3F.h"
#include "TH2F.h"
#include <string>
#include "TString.h"
#include "TStyle.h"
#include "TLegend.h"

#include "TPCReco/IonRangeCalculator.h"


int main(int argc, char **argv) {
    ConfigManager cm;
    boost::property_tree::ptree myConfig = cm.getConfig(argc, argv);
    if(cm.isHelpMode()) return 0;

    const double reference_gas_pressure = myConfig.get<double>("conditions.pressure"); // mbar
    const double reference_gas_temperature = myConfig.get<double>("conditions.temperature"); // K
    const gas_mixture_type reference_gas_mixture = gas_mixture_type::CO2; // see CommonDefinitions.h
    const double reference_particle_Ekin = 3.0; // MeV
    const pid_type reference_particle_PID = pid_type::ALPHA; // see CommonDefinitions.h

    gStyle->SetOptStat(0);
    gStyle->SetNumberContours(999);
    const std::string fname = myConfig.get<std::string>("input.dataFile");
    if (fname.empty()) {
        std::cerr << KRED << "Give the ROOT file with SimEvent: " << RST << argv[0]
                  << " --input.dataFile <file.root> [--input.readNEvents <number of events to draw>]" << std::endl;
        return 1;
    }

    auto f = TFile::Open(fname.c_str());
    TTree *t = nullptr;
    if (f) f->GetObject("TPCData", t);
    if (!t) {
        std::cerr << KRED << "No TPCData tree in: " << RST << fname << std::endl;
        return 1;
    }
    int nEventsToDraw = myConfig.get<int>("input.readNEvents");
    if (nEventsToDraw < 0 || nEventsToDraw > t->GetEntries())
        nEventsToDraw = t->GetEntries();

    auto event = new SimEvent();
    t->SetBranchAddress("SimEvent", &event);
    int nEntries = t->GetEntries();
    auto c = new TCanvas("c", "", 1024, 768);
    c->Print("bragg.pdf[");
    double braggUpperRange = 80; // mm
    double depYZrange = 100; // mm
    TH1D *hall = new TH1D("hall", "A", 200, 0, braggUpperRange);
    auto hXZ = new TH2D("hXZ_DET", "energy deposit, XZ_{DET}-plane;x_{DET}[mm];z_{DET}[mm]", 200, 0, 100,
			200, -depYZrange, depYZrange);
    auto hYZ = new TH2D("hYZ_DET", "energy deposit, YZ_{DET}-plane;y_{DET}[mm];z_{DET}[mm]", 200, -depYZrange, depYZrange,
			200, -depYZrange, depYZrange);
    auto hXY = new TH2D("hXY_DET", "energy deposit, XY_{DET}-plane;x_{DET}[mm];y_{DET}[mm]", 200, 0, 100, 200, -depYZrange, depYZrange);
    auto hRange = new TH1D("hRange", "Range of particles;Range [mm]", 200, 40, braggUpperRange);
    auto hScatDev = new TH1D("hScatDev",
                             "ange between momentum and displacement;arccos(#vec{d} #upoint #vec{p}/(|#vec{d}| #upoint |#vec{p}|)) [deg];",
                             1000, 0, 30);
    auto hScatDev_vs_Ekin = new TH2D("hScatDev_vs_Ekin",
				     "ange between momentum and displacement vs E_{kin};arccos(#vec{d} #upoint #vec{p}/(|#vec{d}| #upoint |#vec{p}|)) [deg];E_{kin} [MeV]",
				     200, 0, 30, 100, 0.0, 5.0);
    for (int i = 0; i < t->GetEntries(); i++) {
        if (i == nEntries)
            break;
        t->GetEntry(i);
        for (const auto &track: event->GetTracks()) {
            int a = track.GetPrimaryParticle().GetA();
            int z = track.GetPrimaryParticle().GetZ();
            double e = track.GetPrimaryParticle().GetKineticEnergy();

            auto start = track.GetStart();
            hRange->Fill(track.GetRange());
	    auto primary_particle_dir = track.GetPrimaryParticle().GetMomentum().Unit(); // true particle direction @ GEN level
            for (const auto &hit: track.GetHits()) {
	      auto pos = hit.GetPosition(); // DET coordinate system, LAB reference frame
	      auto d = ((pos - start).Dot(primary_particle_dir))*primary_particle_dir; // component parallel to true particle direction @ GEN level
                auto eDep = hit.GetEnergy(); // LAB reference frame
                hXZ->Fill(pos.X(), pos.Z(), eDep);
                hYZ->Fill(pos.Y(), pos.Z(), eDep);
                hXY->Fill(pos.X(), pos.Y(), eDep);
                hall->Fill(d.Mag(), eDep);
            }
            auto cos = (track.GetStop() - track.GetStart()).Dot(track.GetPrimaryParticle().GetMomentum().Unit()) /
                       (track.GetRange());
            hScatDev->Fill(TMath::ACos(cos) * 180 / TMath::Pi());
            hScatDev_vs_Ekin->Fill(TMath::ACos(cos) * 180 / TMath::Pi(),track.GetPrimaryParticle().GetKineticEnergy());
            if (i < nEventsToDraw) {
                // it is not optimal to have two loops over tracks, but now we avoid allocating
                // TH1Ds on every event when it is not being drawn
                auto h = std::make_unique<TH1D>("h", Form("E=%.2fMeV A=%d Z=%d event=%d", e, a, z, i), 100, 0,
                                                braggUpperRange);
                for (const auto &hit: track.GetHits()) {
                    auto pos = hit.GetPosition();
                    auto d = pos - start;
                    auto eDep = hit.GetEnergy();
                    h->Fill(d.Mag(), eDep);
                }
                h->Scale(1 / h->GetBinWidth(1));
                h->GetXaxis()->SetTitle("Distance [mm]");
                h->GetYaxis()->SetTitle("Energy deposit [MeV/mm]");
                h->Draw("hist");
                c->Print("bragg.pdf");
            }
        }

        /*
        //alternative using iterators instead of range based for loops (C++11) and no auto:
        for(SimTracksIterator trackIter=event->TracksBegin(); trackIter!=event->TracksEnd();trackIter++)
        {
            int a=trackIter->GetA();
            int z=trackIter->GetZ();
            double e=trackIter->GetEnergy();
            double range=trackIter->GetLength();
            TH1D* h=new TH1D("h",Form("E=%.2fMeV A=%d Z=%d event=%d",e,a,z,i),100,0,1.2*range);
            TVector3 start=trackIter->GetStart();
            for(SimHitsIterator hitIter=trackIter->HitsBegin(); hitIter!=trackIter->HitsEnd();hitIter++)
            {
                TVector3 pos=hitIter->GetPosition();
                TVector3 d=pos-start;
                h->Fill(d.Mag(),hitIter->GetEnergy());
            }
            h->Draw("hist");
            c->Print("bragg.pdf");
            delete h;
        }
        */

    }

    auto rCal = std::make_unique<IonRangeCalculator>(reference_gas_mixture, reference_gas_pressure, reference_gas_temperature);
    auto g = rCal->getIonBraggCurveMeVPerMM(reference_particle_PID, reference_particle_Ekin, 1000);

    c->SetGridx();
    c->SetGridy();

    hall->Scale(1. / t->GetEntries());
    std::cout << "Total deposit: " << hall->Integral() << " "
              << rCal->getIonBraggCurveIntegralMeV(reference_particle_PID, reference_particle_Ekin, 1000) << std::endl;
    hall->Scale(1 / hall->GetBinWidth(1));
    hall->GetXaxis()->SetTitle("Distance [mm]");
    hall->GetYaxis()->SetTitle("Energy deposit [MeV/mm]");
    hall->SetFillColorAlpha(kBlue - 6, 0.4);
    hall->SetTitle(Form("E_{k} = %.2f MeV, p = %.0f mbar", reference_particle_Ekin, reference_gas_pressure) );
    hall->Draw("hist");
    g.SetLineColor(kRed);
    g.SetLineWidth(2);
    g.Draw("SAME L");

    auto l = new TLegend(0.7, 0.7, 0.9, 0.9);
    l->AddEntry(&g, "SRIM", "l");
    l->AddEntry(hall, "Geant4", "f");
    l->Draw();


    c->Print("bragg.pdf");
    hXY->Draw("colz");
    c->Print("bragg.pdf");
    hXZ->Draw("colz");
    c->Print("bragg.pdf");
    hYZ->Draw("colz");
    c->Print("bragg.pdf");
    hRange->Draw();
    c->Print("bragg.pdf");

    c->SetLogy();
    hScatDev->Draw();
    c->Print("bragg.pdf");
    c->SetLogy(0);
    hScatDev_vs_Ekin->Draw("colz");
    c->Print("bragg.pdf");

    c->Print("bragg.pdf]");
}
