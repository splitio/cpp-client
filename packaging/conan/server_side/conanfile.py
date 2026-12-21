"""Conan recipe of server-side: the server-side product: any key is evaluated, the key is passed on every call; localhost mode, Redis and storage-wrapper consumer modes, segment definitions.
Its own version is the one in versions/server_side; its compatible split-commons range comes from versions/commons.

    conan create packaging/conan/commons --build=missing
    conan create packaging/conan/server_side --build=missing
"""
import os

from conan import ConanFile
from conan.tools.build import check_min_cppstd
from conan.tools.cmake import CMake, CMakeDeps, CMakeToolchain, cmake_layout
from conan.tools.files import copy, load, rmdir, save

REPO_ROOT = os.path.join("..", "..", "..")


class SplitServerSideConan(ConanFile):
    name = "split-server-side"
    license = "Apache-2.0"
    url = "https://github.com/harness/cpp-client"
    description = "Harness FME (Split) C++ SDK, the server-side product: any key is evaluated, the key is passed on every call; localhost mode, Redis and storage-wrapper consumer modes, segment definitions"
    topics = ("feature-flags", "harness", "split", "fme")
    settings = "os", "arch", "compiler", "build_type"
    options = {"shared": [True, False], "fPIC": [True, False]}
    default_options = {"shared": False, "fPIC": True}
    package_type = "library"

    def set_version(self):
        self.version = load(self, os.path.join(self.recipe_folder, REPO_ROOT, "versions", "server_side")).strip()

    def export_sources(self):
        root = os.path.join(self.recipe_folder, REPO_ROOT)
        for pattern in ("CMakeLists.txt", "LICENSE", "versions/*", "cmake/*", "include/*", "src/*"):
            copy(self, pattern, src=root, dst=self.export_sources_folder)

    def config_options(self):
        if self.settings.os == "Windows":
            self.options.rm_safe("fPIC")

    def configure(self):
        if self.options.shared:
            self.options.rm_safe("fPIC")
        self.options["split-commons"].shared = self.options.shared

    def layout(self):
        cmake_layout(self)

    def validate(self):
        check_min_cppstd(self, 17)

    def export(self):
        # The commons version this source tree builds with, kept in the recipe so a recipe in the Conan
        # cache (where versions/ is not) still derives the same compatible range.
        version = load(self, os.path.join(self.recipe_folder, REPO_ROOT, "versions", "commons")).strip()
        save(self, os.path.join(self.export_folder, "commons_version"), version)

    def _commons_version(self):
        return load(self, os.path.join(self.recipe_folder, "commons_version")).strip()

    def _commons_requirement(self):
        version = self._commons_version()
        numeric_core = version.split("-", 1)[0]
        major, minor, _ = (int(part) for part in numeric_core.split("."))
        upper = f"0.{minor + 1}.0" if major == 0 else f"{major + 1}.0.0"
        prerelease = ", include_prerelease" if "-" in version else ""
        return f"split-commons/[>={version} <{upper}{prerelease}]"

    def requirements(self):
        # Patches share a 0.x minor; post-1.0 releases share a major.
        self.requires(self._commons_requirement(), transitive_headers=True, transitive_libs=True)
        self.requires("hiredis/[>=1.2 <2]", options={"with_ssl": True})

    def generate(self):
        CMakeDeps(self).generate()
        tc = CMakeToolchain(self)
        tc.variables["SPLIT_BUILD_TESTS"] = False
        tc.variables["SPLIT_FETCH_DEPENDENCIES"] = False
        tc.variables["SPLIT_SERVER_SIDE"] = True
        tc.variables["SPLIT_CLIENT_SIDE"] = False
        tc.variables["SPLIT_WARNINGS_AS_ERRORS"] = False
        tc.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()

    def package(self):
        copy(self, "LICENSE", src=self.source_folder, dst=os.path.join(self.package_folder, "licenses"))
        # Only this product: the commons come from the split-commons package.
        CMake(self).install(component="server_side")
        rmdir(self, os.path.join(self.package_folder, "share", "doc", "split-sdk"))
        rmdir(self, os.path.join(self.package_folder, "lib", "cmake"))
        rmdir(self, os.path.join(self.package_folder, "lib", "split-sdk"))

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "split-server-side")
        self.cpp_info.set_property("cmake_target_name", "split::server_side")
        self.cpp_info.libs = ["split_server_side"]
        self.cpp_info.requires = ["split-commons::commons", "hiredis::hiredis"]
        if self.settings.os in ("Linux", "FreeBSD"):
            self.cpp_info.system_libs = ["pthread"]
