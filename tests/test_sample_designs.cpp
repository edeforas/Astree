// this file is covered by the GNU LESSER GENERAL PUBLIC LICENSE Version 3 or later
// please see LICENSE.txt for more details and licensing issues
// copyright Etienne de Foras (the author) mailto: etienne.deforas@gmail.com

#include "DeviceIo.h"
#include "DeviceOptimizerAmoeba.h"
#include "GlassCatalogIo.h"
#include "GlassManager.h"
#include "OpticalDevice.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

namespace
{
void test(bool condition, const std::string& message)
{
    if (condition)
        return;

    std::cerr << "Test failed: " << message << std::endl;
    std::exit(EXIT_FAILURE);
}

void loadGlassCatalogs()
{
    for (const auto& entry : std::filesystem::directory_iterator(ASTREE_GLASS_DIR))
    {
        std::string extension = entry.path().extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char character) {
                return static_cast<char>(std::tolower(character));
            });
        if (entry.is_regular_file() && extension == ".agf")
            test(GlassCatalogIO::load(entry.path().string(), GlassManager::singleton()),
                "glass catalog should load: " + entry.path().filename().string());
    }
}

void validateDesign(const char* filename, double expectedFNumber)
{
    const std::filesystem::path path =
        std::filesystem::path(ASTREE_SAMPLES_DIR) / "refractors" / filename;
    std::unique_ptr<OpticalDevice> device(DeviceIo::load(path.string()));
    test(device != nullptr, "sample design should load: " + path.string());

    for (int surface = 0; surface < device->nb_surface(); ++surface)
    {
        const std::string type = device->type(surface);
        if (type != "Air" && type != "stop" && type != "image")
            test(GlassManager::singleton().exist(type),
                path.filename().string() + " uses unavailable glass " + type);
    }

    const ImageQuality quality = device->get_image_quality();
    test(std::isfinite(quality.dFNumber) && quality.dFNumber < 100.0,
        path.filename().string() + " should have a finite f-number");
    test(std::abs(quality.dFNumber - expectedFNumber) < 0.35,
        path.filename().string() + " should be close to its labeled f-number");
    test(quality.nb_angles() >= 3, path.filename().string() + " should trace field angles");
    const double sampleAngle = quality.vdAngles[1] * 3.14159265358979323846 / 180.0;
    const double effectiveFocalLength = std::abs(quality.vdDist[1]) / std::tan(sampleAngle);
    test(std::isfinite(effectiveFocalLength) &&
         std::abs(effectiveFocalLength - 50.0) < 3.0,
        path.filename().string() + " should have a focal length near 50 mm");
    test(quality.vdSpotvsAiry.front() < 2.0,
        path.filename().string() + " should have a compact on-axis spot");
    test(quality.vdSpotvsAiry.back() < 6.5,
        path.filename().string() + " should have a controlled edge-field spot");

    for (int angle = 0; angle < quality.nb_angles(); ++angle)
    {
        test(std::isfinite(quality.vdSpotvsAiry[static_cast<std::size_t>(angle)]),
            path.filename().string() + " should produce finite spot ratios");
        test(quality.vdVignetting[static_cast<std::size_t>(angle)] > 0.0,
            path.filename().string() + " should transmit rays at every sampled field");
    }
    std::cout << path.filename().string() << ": f/" << quality.dFNumber
              << ", approx " << effectiveFocalLength << " mm EFL, edge "
              << quality.vdSpotvsAiry.back() << " Airy" << std::endl;
}

void validateDoubleGaussRadiusOptimization()
{
    const std::filesystem::path path =
        std::filesystem::path(ASTREE_SAMPLES_DIR) / "refractors" /
        "Double_Gauss_50_F5.6.astree";
    std::unique_ptr<OpticalDevice> device(DeviceIo::load(path.string()));
    test(device != nullptr, "Double Gauss sample should load for optimization");

    const double originalRadius = device->get(0, RADIUS_CURVATURE);
    const double degradedRadius = originalRadius * 1.05;
    device->set(0, RADIUS_CURVATURE, degradedRadius);
    const ImageQuality initialQuality = device->get_image_quality();
    const double initialSpotSize = initialQuality.vdSpotSize[0];

    DeviceOptimizerAmoeba optimizer;
    optimizer.set_device(device.get());
    optimizer.set_merit_function(eCenterOnly);
    optimizer.set_min_vignetting(0.0);
    optimizer.add_parameter(0, "RCurv");
    const OptimizerResult result = optimizer.optimize();

    test(result == eBetterSolutionFound,
        "Nelder-Mead should improve a perturbed Double Gauss radius");
    test(device->get(0, RADIUS_CURVATURE) != degradedRadius,
        "Nelder-Mead should update the perturbed Double Gauss radius");
    test(device->get_image_quality().vdSpotSize[0] < initialSpotSize,
        "Nelder-Mead should reduce the perturbed Double Gauss spot");
}

void validateMicroscope()
{
    const std::filesystem::path path =
        std::filesystem::path(ASTREE_SAMPLES_DIR) / "microscopes" /
        "Microscope_10x_Tessar_Objective.astree";
    std::unique_ptr<OpticalDevice> device(DeviceIo::load(path.string()));
    test(device != nullptr, "microscope sample should load: " + path.string());

    for (int surface = 0; surface < device->nb_surface(); ++surface)
    {
        const std::string type = device->type(surface);
        if (type != "Air" && type != "stop" && type != "image" &&
            type != "perfect_lens")
            test(GlassManager::singleton().exist(type),
                path.filename().string() + " uses unavailable glass " + type);
    }

    const ImageQuality quality = device->get_image_quality();
    test(quality.nb_angles() >= 3, "microscope should trace field angles");
    const double sampleAngle = quality.vdAngles[1] * 3.14159265358979323846 / 180.0;
    const double specimenHeight = 10.0 * std::tan(sampleAngle);
    const double magnification = std::abs(quality.vdDist[1]) / specimenHeight;
    test(std::isfinite(magnification) && magnification > 0.0,
        "microscope should form a finite-magnification image");
    test(std::abs(magnification - 10.0) < 2.0,
        "microscope should provide approximately 10x magnification");
    test(quality.vdVignetting.back() > 0.0,
        "microscope should transmit rays at the edge of its field");
    test(quality.vdSpotvsAiry.front() < 1.0,
        "microscope should have a compact on-axis spot");
    test(quality.vdSpotvsAiry.back() < 2.0,
        "microscope should have a controlled edge-field spot");
    for (int angle = 0; angle < quality.nb_angles(); ++angle)
    {
        test(std::isfinite(quality.vdSpotvsAiry[static_cast<std::size_t>(angle)]),
            "microscope should produce finite spot ratios");
        test(quality.vdVignetting[static_cast<std::size_t>(angle)] > 0.0,
            "microscope should transmit rays at every sampled field");
    }
    std::cout << path.filename().string() << ": approx " << magnification
              << "x, f/" << quality.dFNumber << ", center "
              << quality.vdSpotvsAiry.front() << ", edge "
              << quality.vdSpotvsAiry.back() << " Airy, edge transmission "
              << quality.vdVignetting.back()
              << std::endl;
}
}

int main()
{
    loadGlassCatalogs();
    validateDesign("Tessar_50_F5.6.astree", 5.6);
    validateDesign("Double_Gauss_50_F5.6.astree", 5.6);
    validateDoubleGaussRadiusOptimization();
    validateMicroscope();
    return 0;
}
