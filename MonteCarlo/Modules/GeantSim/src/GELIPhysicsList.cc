/**
 * @file GELIPhysicsList.cc
 * @author     Piotr Podlaski
 * @brief      Implementation of GELIPhysicsList class
 */

#include "G4ParticleDefinition.hh"
#include "G4ProcessManager.hh"
#include "G4PhysicsListHelper.hh"
#include "G4hMultipleScattering.hh"
#include "G4ComptonScattering.hh"
#include "G4GammaConversion.hh"
#include "G4PhotoElectricEffect.hh"
#include "G4eIonisation.hh"
#include "G4eBremsstrahlung.hh"
#include "G4eplusAnnihilation.hh"
#include "G4ionIonisation.hh"
#include "G4hIonisation.hh"
#include "G4IonParametrisedLossModel.hh"
#include "G4WentzelVIModel.hh"
#include "G4CoulombScattering.hh"
#include "G4eCoulombScatteringModel.hh"
#include "G4IonCoulombScatteringModel.hh"
#include "G4NuclearStopping.hh"
#include "G4EmParameters.hh"
#include "G4MscStepLimitType.hh"
#include <map>
#include "G4LossTableManager.hh"
#include "G4UAtomicDeexcitation.hh"
#include "G4SystemOfUnits.hh"
#include "GELIPhysicsList.hh"
#include "G4SystemOfUnits.hh"
#include "G4ParticleTypes.hh"
#include "G4UnitsTable.hh"
#include "G4ios.hh"
#include "G4eMultipleScattering.hh"

#include "CentralConfig.hh"


GELIPhysicsList::GELIPhysicsList() :
  G4VUserPhysicsList() {
    auto cc = CentralConfig::GetInstance();
    enableAlphaStraggling = cc->Get<bool>("EnableAlphaStraggling");
    // "default": G4ionIonisation default models; "ICRU73": ICRU73 stopping powers for the ions heavier
    // than He (G4IonParametrisedLossModel), with the gas built as G4_CARBON_DIOXIDE (MaterialBuilder)
    ionStoppingModel = cc->GetOr<std::string>("IonStoppingModel", "default");
    if(ionStoppingModel!="default" && ionStoppingModel!="ICRU73"){
        throw std::runtime_error("GeantSim: unknown IonStoppingModel "+ionStoppingModel+" (default, ICRU73)");
    }
    // angular scattering model of alpha/He3 (used when EnableAlphaStraggling is true) and of GenericIon
    // (when EnableIonMsc is true); the default reproduces the previous physics list
    alphaMscModel = cc->GetOr<std::string>("AlphaMscModel", "Urban");
    if(alphaMscModel!="Urban" && alphaMscModel!="WentzelVI" && alphaMscModel!="SingleScattering"){
        throw std::runtime_error("GeantSim: unknown AlphaMscModel "+alphaMscModel+" (Urban, WentzelVI, SingleScattering)");
    }
    enableIonMsc = cc->GetOr<bool>("EnableIonMsc", false);
    enableNuclearStopping = cc->GetOr<bool>("NuclearStopping", false);
    G4cout << "GELIPhysicsList: EnableAlphaStraggling=" << enableAlphaStraggling
           << " AlphaMscModel=" << alphaMscModel << " EnableIonMsc=" << enableIonMsc
           << " NuclearStopping=" << enableNuclearStopping
           << " IonStoppingModel=" << ionStoppingModel << G4endl;
    defaultCutValue = 0* millimeter;
    cutForGamma = defaultCutValue;
    cutForElectron = defaultCutValue;
    cutForPositron = defaultCutValue;
    cutForProton = defaultCutValue;

    SetVerboseLevel(1);
}


GELIPhysicsList::~GELIPhysicsList() = default;


void GELIPhysicsList::ConstructParticle() {
    // In this method, static member functions should be called
    // for all particles which you want to use.
    // This ensures that objects of these particle types will be
    // created in the program.

    ConstructBosons();
    ConstructLeptons();
    ConstructBarions();
    ConstructIons();
}

//....oooOO0OOooo........oooOO0OOooo........oooOO0OOooo........oooOO0OOooo....
void GELIPhysicsList::ConstructIons() {

    G4Deuteron::DeuteronDefinition();
    G4Triton::TritonDefinition();
    G4Alpha::AlphaDefinition();
    G4GenericIon::GenericIonDefinition();
}

void GELIPhysicsList::ConstructBosons() {

    // gamma
    G4Gamma::GammaDefinition();

    // optical photon
    G4OpticalPhoton::OpticalPhotonDefinition();
}

void GELIPhysicsList::ConstructLeptons() {
    // leptons
    G4Electron::ElectronDefinition();
    G4Positron::PositronDefinition();
}


void GELIPhysicsList::ConstructBarions() {
    //  barions
    G4Proton::ProtonDefinition();
    G4AntiProton::AntiProtonDefinition();
}


void GELIPhysicsList::ConstructProcess() {
    AddTransportation();
    ConstructEM();

}


// Optional multiple-scattering parameters; a parameter absent from the config keeps the Geant4 default.
// The MuHad parameters apply to all non-e+- particles with msc (alpha, He3, protons, GenericIon).
void GELIPhysicsList::ConfigureMscParameters() const {
    auto cc = CentralConfig::GetInstance();
    G4EmParameters* param = G4EmParameters::Instance();

    if(cc->Has("MscMuHadLateralDisplacement")) {
        param->SetMuHadLateralDisplacement(cc->Get<bool>("MscMuHadLateralDisplacement"));
    }
    if(cc->Has("MscMuHadStepLimitType")) {
        static const std::map<std::string, G4MscStepLimitType> types = {
            {"Minimal", fMinimal}, {"UseSafety", fUseSafety},
            {"UseSafetyPlus", fUseSafetyPlus}, {"UseDistanceToBoundary", fUseDistanceToBoundary}};
        auto name = cc->Get<std::string>("MscMuHadStepLimitType");
        auto it = types.find(name);
        if(it==types.end()) {
            throw std::runtime_error("GeantSim: unknown MscMuHadStepLimitType "+name+
                                     " (Minimal, UseSafety, UseSafetyPlus, UseDistanceToBoundary)");
        }
        param->SetMscMuHadStepLimitType(it->second);
    }
    if(cc->Has("MscMuHadRangeFactor")) {
        param->SetMscMuHadRangeFactor(cc->Get<double>("MscMuHadRangeFactor"));
    }
    // msc/single scattering boundary (WentzelVI and Coulomb scattering only), in rad
    if(cc->Has("MscThetaLimit")) {
        param->SetMscThetaLimit(cc->Get<double>("MscThetaLimit"));
    } else if(alphaMscModel=="SingleScattering") {
        param->SetMscThetaLimit(0.0); // single scattering at all angles
    }
    if(cc->Has("FactorForAngleLimit")) {
        param->SetFactorForAngleLimit(cc->Get<double>("FactorForAngleLimit"));
    }

    G4cout << "GELIPhysicsList: MuHadLateralDisplacement=" << param->MuHadLateralDisplacement()
           << " MscMuHadStepLimitType=" << param->MscMuHadStepLimitType()
           << " MscMuHadRangeFactor=" << param->MscMuHadRangeFactor()
           << " MscThetaLimit=" << param->MscThetaLimit()
           << " FactorForAngleLimit=" << param->FactorForAngleLimit() << G4endl;
}


// angular scattering of alpha, He3 and GenericIon according to AlphaMscModel
void GELIPhysicsList::AddIonScattering(G4ParticleDefinition *particle) const {
    G4PhysicsListHelper *ph = G4PhysicsListHelper::GetPhysicsListHelper();
    const bool isGenericIon = particle->GetParticleName()=="GenericIon";

    if(alphaMscModel=="Urban") {
        // G4hMultipleScattering uses G4UrbanMscModel when no model is set
        auto msc = isGenericIon ? new G4hMultipleScattering("ionmsc") : new G4hMultipleScattering();
        particle->GetProcessManager()->AddProcess(msc, -1, 1, 1);
    } else if(alphaMscModel=="WentzelVI") {
        auto msc = new G4hMultipleScattering(isGenericIon ? "ionmsc" : "msc");
        msc->SetEmModel(new G4WentzelVIModel());
        ph->RegisterProcess(msc, particle);
        auto ss = new G4CoulombScattering();
        if(isGenericIon) ss->SetEmModel(new G4IonCoulombScatteringModel());
        ph->RegisterProcess(ss, particle);
    } else { // SingleScattering
        auto ss = new G4CoulombScattering();
        if(isGenericIon) ss->SetEmModel(new G4IonCoulombScatteringModel());
        else ss->SetEmModel(new G4eCoulombScatteringModel());
        ph->RegisterProcess(ss, particle);
    }
}


void GELIPhysicsList::ConstructEM() {
    ConfigureMscParameters();
    G4PhysicsListHelper *ph = G4PhysicsListHelper::GetPhysicsListHelper();
    auto particleIterator = GetParticleIterator();
    particleIterator->reset();
    while ((*particleIterator)()) {
        G4ParticleDefinition *particle = particleIterator->value();
        G4ProcessManager *pmanager = particle->GetProcessManager();
        G4String particleName = particle->GetParticleName();

        auto eIoni = new G4eIonisation();
        auto eBrem = new G4eBremsstrahlung();
        eIoni->SetStepFunction(0.000001, 500 * um);

        G4EmParameters* param = G4EmParameters::Instance();
        param->SetMinEnergy(10*CLHEP::eV);
        param->SetLowestElectronEnergy(0*CLHEP::eV);
        param->ActivateAngularGeneratorForIonisation(true);
        param->SetStepFunction(1E-6, 50*um);
        param->SetStepFunctionMuHad(1E-6, 50*um);
        param->SetStepFunctionLightIons(1E-6, 50*um);
        param->SetStepFunctionIons(1E-6, 50*um);

        if (particleName == "gamma") {
            //gamma
            ph->RegisterProcess(new G4PhotoElectricEffect(), particle);
            ph->RegisterProcess(new G4ComptonScattering(), particle);
            ph->RegisterProcess(new G4GammaConversion(), particle);
        } else if (particleName == "e-") {
            //electron
            ph->RegisterProcess(eIoni, particle);
            ph->RegisterProcess(eBrem, particle);
            ph->RegisterProcess(new G4eMultipleScattering(), particle);
        } else if (particleName == "e+") {
            //positron
            ph->RegisterProcess(eIoni, particle);
            ph->RegisterProcess(eBrem, particle);
            ph->RegisterProcess(new G4eMultipleScattering(), particle);
            ph->RegisterProcess(new G4eplusAnnihilation(), particle);

        } else if (particleName == "proton") {
            //proton
            auto hIoni = new G4hIonisation();
            hIoni->SetStepFunction(0.000001, 50 * um);
            pmanager->AddProcess(new G4hMultipleScattering, -1, 1, 1);
            ph->RegisterProcess(hIoni, particle);

        } else if (particleName == "alpha" ||
                   particleName == "He3") {

            auto ionIoni = new G4ionIonisation();
            ionIoni->SetStepFunction(0.000001, 50 * um);
            if(enableAlphaStraggling) AddIonScattering(particle);
            ph->RegisterProcess(ionIoni, particle);
            if(enableNuclearStopping) {
                auto nucStop = new G4NuclearStopping();
                nucStop->SetMaxKinEnergy(1*MeV);
                ph->RegisterProcess(nucStop, particle);
            }

        } else if (particleName == "GenericIon") {

            auto ionIoni = new G4ionIonisation();
            ionIoni->SetStepFunction(0.000001, 50 * um);
            if(ionStoppingModel=="ICRU73") ionIoni->SetEmModel(new G4IonParametrisedLossModel());
            pmanager->AddProcess(ionIoni,     -1, 2,2);
            ph->RegisterProcess(ionIoni, particle);
            if(enableIonMsc) AddIonScattering(particle);
            if(enableNuclearStopping) {
                auto nucStop = new G4NuclearStopping();
                nucStop->SetMaxKinEnergy(1*MeV);
                ph->RegisterProcess(nucStop, particle);
            }

        } else if (particleName == "anti_proton") {
            //antiproton
            pmanager->AddProcess(new G4hMultipleScattering, -1, 1, 1);
        }
    }
}


void GELIPhysicsList::SetCuts() {
    ////////////////////////////////// HACK by MC - 5 May 2025
    // forcing low-energy limit for production
    //G4ProductionCutsTable::GetProductionCutsTable()->SetEnergyRange(100*eV, 100.*MeV);
    ////////////////////////////////// HACK by MC - 5 May 2025
    if (verboseLevel > 0) {
        G4cout << "GELIPhysicsList::SetCuts:";
        G4cout << "CutLength : " << G4BestUnit(defaultCutValue, "Length") << G4endl;
    }

    // set cut values for gamma at first and for e- second and next for e+,
    // because some processes for e+/e- need cut values for gamma
    SetCutValue(cutForGamma, "gamma");
    SetCutValue(cutForElectron, "e-");
    SetCutValue(cutForPositron, "e+");

    // set cut values for proton and anti_proton before all other hadrons
    // because some processes for hadrons need cut values for proton/anti_proton
    SetCutValue(cutForProton, "proton");
    SetCutValue(cutForProton, "anti_proton");

    //  SetCutValueForOthers(defaultCutValue);

    if (verboseLevel > 0) DumpCutValuesTable();
}


//....oooOO0OOooo........oooOO0OOooo........oooOO0OOooo........oooOO0OOooo....

//....oooOO0OOooo........oooOO0OOooo........oooOO0OOooo........oooOO0OOooo....

//....oooOO0OOooo........oooOO0OOooo........oooOO0OOooo........oooOO0OOooo....

//....oooOO0OOooo........oooOO0OOooo........oooOO0OOooo........oooOO0OOooo....

//....oooOO0OOooo........oooOO0OOooo........oooOO0OOooo........oooOO0OOooo....

//....oooOO0OOooo........oooOO0OOooo........oooOO0OOooo........oooOO0OOooo....

//....oooOO0OOooo........oooOO0OOooo........oooOO0OOooo........oooOO0OOooo....






