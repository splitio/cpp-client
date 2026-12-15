"""Conan recipe of split-commons: the library both products share (evaluation, synchronization, streaming,
recording and the factory machinery). The version is the one in versions/commons.

    conan create packaging/conan/commons --build=missing
"""
import os

from conan import ConanFile
from conan.tools.build import check_min_cppstd
from conan.tools.cmake import CMake, CMakeDeps, CMakeToolchain, cmake_layout
from conan.tools.files import copy, get, load, rmdir

REPO_ROOT = os.path.join("..", "..", "..")

# The OpenFeature C++ SDK has no CMake build and no Conan or vcpkg package: the provider compiles its sources.
# Same release and hash as cmake/openfeature-source.cmake.
OPENFEATURE_SDK_URL = "https://github.com/open-feature/cpp-sdk/archive/refs/tags/v0.1.4.tar.gz"
OPENFEATURE_SDK_SHA256 = "16b4e2805576d08e7dfc7080074f7263c48f301fb8684b07726fa98c955387d3"
OPENFEATURE_SDK_DIR = "openfeature-cpp-sdk"


class SplitCommonsConan(ConanFile):
    name = "split-commons"
    license = "Apache-2.0"
    url = "https://github.com/harness/cpp-client"
    description = "Harness FME (Split) C++ SDK: the shared core of the server-side and client-side products"
    topics = ("feature-flags", "harness", "split", "fme")
    settings = "os", "arch", "compiler", "build_type"
    options = {"shared": [True, False], "fPIC": [True, False], "openfeature": [True, False]}
    default_options = {"shared": False, "fPIC": True, "openfeature": False}
    package_type = "library"

    def set_version(self):
        self.version = load(self, os.path.join(self.recipe_folder, REPO_ROOT, "versions", "commons")).strip()

    def export_sources(self):
        root = os.path.join(self.recipe_folder, REPO_ROOT)
        for pattern in ("CMakeLists.txt", "LICENSE", "versions/*", "changelogs/commons.md", "cmake/*", "include/*", "src/*"):
            copy(self, pattern, src=root, dst=self.export_sources_folder)

    def source(self):
        # Small and pinned by hash; only compiled when the openfeature option is on.
        get(self, OPENFEATURE_SDK_URL, sha256=OPENFEATURE_SDK_SHA256, destination=OPENFEATURE_SDK_DIR, strip_root=True)

    def config_options(self):
        if self.settings.os == "Windows":
            self.options.rm_safe("fPIC")

    def configure(self):
        if self.options.shared:
            self.options.rm_safe("fPIC")

    def layout(self):
        cmake_layout(self)

    def validate(self):
        check_min_cppstd(self, 17)

    def requirements(self):
        # Visible to the products' packages too: a product's build compiles the commons from the same source
        # tree (to link against) and so needs the same dependencies.
        for requirement in ("libcurl/[>=7.68 <9]", "zlib/[>=1.2 <2]", "pcre2/[>=10.40 <11]", "nlohmann_json/[>=3.11 <4]"):
            self.requires(requirement, transitive_headers=True, transitive_libs=True)
        if self.options.openfeature:
            self.requires("abseil/[>=20240116.2 <21000000]", transitive_headers=True, transitive_libs=True)

    def generate(self):
        CMakeDeps(self).generate()
        tc = CMakeToolchain(self)
        tc.variables["SPLIT_BUILD_TESTS"] = False
        tc.variables["SPLIT_FETCH_DEPENDENCIES"] = False
        tc.variables["SPLIT_SERVER_SIDE"] = False
        tc.variables["SPLIT_CLIENT_SIDE"] = False
        tc.variables["SPLIT_OPENFEATURE"] = bool(self.options.openfeature)
        if self.options.openfeature:
            tc.variables["FETCHCONTENT_SOURCE_DIR_OPENFEATURE_CPP_SDK"] = os.path.join(self.source_folder, OPENFEATURE_SDK_DIR)
            # Required only so a missing Abseil fails the configuration instead of skipping the provider.
            tc.variables["SPLIT_REQUIRE_OPENFEATURE_INSTALL"] = True
        tc.variables["SPLIT_WARNINGS_AS_ERRORS"] = False
        tc.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()

    def package(self):
        copy(self, "LICENSE", src=self.source_folder, dst=os.path.join(self.package_folder, "licenses"))
        cmake = CMake(self)
        cmake.install(component="commons")
        if self.options.openfeature:
            cmake.install(component="openfeature")
        # Consumers get their targets from Conan's generators, not from the installed CMake package.
        rmdir(self, os.path.join(self.package_folder, "lib", "cmake"))
        rmdir(self, os.path.join(self.package_folder, "share"))

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "split-commons")
        commons = self.cpp_info.components["commons"]
        commons.set_property("cmake_target_name", "split::commons")
        commons.libs = ["split_commons"]
        commons.requires = ["libcurl::libcurl", "zlib::zlib", "pcre2::pcre2", "nlohmann_json::nlohmann_json"]
        if self.settings.os in ("Linux", "FreeBSD"):
            commons.system_libs = ["pthread"]
        elif self.settings.os == "Windows":
            commons.system_libs = ["ws2_32"]
        if self.options.openfeature:
            provider = self.cpp_info.components["openfeature"]
            provider.set_property("cmake_target_name", "split::openfeature")
            provider.libs = ["split_openfeature", "openfeature_cpp"]
            provider.libdirs = ["lib", os.path.join("lib", "split-sdk")]
            provider.requires = ["commons", "abseil::absl_status", "abseil::absl_statusor"]
