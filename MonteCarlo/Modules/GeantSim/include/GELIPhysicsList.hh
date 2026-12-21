/**
 * @file GELIPhysicsList.hh
 * @author     Piotr Podlaski
 * @brief      Definition of GELIPhysicsList class
 */

#ifndef GELIPhysicsList_h
#define GELIPhysicsList_h 1

#include "G4VUserPhysicsList.hh"
#include "G4EmStandardPhysics_option4.hh"
#include "globals.hh"
#include <string>

class G4GammaConversion;

class G4ComptonScattering;

class G4PhotoElectricEffect;

class G4eIonisation;

class G4eBremsstrahlung;

class G4ParticleDefinition;


class GELIPhysicsList : public G4VUserPhysicsList {
public:
    GELIPhysicsList();

    ~GELIPhysicsList() override;

protected:
    // Construct particle and physics
    void ConstructParticle() override;

    void ConstructProcess() override;

    void SetCuts() override;

private:

    G4double cutForGamma;
    G4double cutForElectron;
    G4double cutForPositron;
    G4double cutForProton;
    bool enableAlphaStraggling{false};
    std::string ionStoppingModel{"default"};
    // angular scattering of alpha/He3 (and of GenericIon if enableIonMsc):
    // "Urban" (G4hMultipleScattering default), "WentzelVI" (WentzelVI msc + single Coulomb scattering
    // above the msc angular limit), "SingleScattering" (single Coulomb scattering only)
    std::string alphaMscModel{"Urban"};
    bool enableIonMsc{false};          ///< angular scattering also for GenericIon (12C, 16O, ...)
    bool enableNuclearStopping{false}; ///< G4NuclearStopping for alpha, He3 and GenericIon

    void ConfigureMscParameters() const;
    void AddIonScattering(G4ParticleDefinition *particle) const;

protected:
    // these methods Construct particles
    static void ConstructBosons();

    static void ConstructLeptons();

    static void ConstructBarions();

    static void ConstructIons();

protected:

    void ConstructEM();

private:

};

#endif



