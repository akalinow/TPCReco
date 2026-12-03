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


void GELIPhysicsList::ConstructEM() {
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
	    if(enableAlphaStraggling) {
	      pmanager->AddProcess(new G4hMultipleScattering,-1, 1,1);
	    }
            ph->RegisterProcess(ionIoni, particle);

        } else if (particleName == "GenericIon") {

            auto ionIoni = new G4ionIonisation();
            ionIoni->SetStepFunction(0.000001, 50 * um);
            if(ionStoppingModel=="ICRU73") ionIoni->SetEmModel(new G4IonParametrisedLossModel());
            pmanager->AddProcess(ionIoni,     -1, 2,2);
            ph->RegisterProcess(ionIoni, particle);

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






