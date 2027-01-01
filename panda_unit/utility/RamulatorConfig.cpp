// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Standalone integration test for production XML/YAML resolution.
#include "ramulator_config.hpp"
#include "ramulator_sha256.hpp"
#include <yaml-cpp/yaml.h>
#include <pugixml.hpp>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <functional>
#include <stdexcept>
namespace fs = std::filesystem;
// Validation must execute in Release builds too, including calls to the
// production resolver inside a check. Evaluate each condition exactly once.
#define CHECK(condition) \
   do \
   { \
      if(!(condition)) \
         throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + \
                                  ": check failed: " #condition); \
   } while(false)

int main(int argc, char** argv) try
{
   CHECK(argc == 3);
   const fs::path library = argv[1], directory = argv[2];
   fs::create_directories(directory);
   unsigned checks = 0;
   auto write = [&](const std::string& name, const std::string& value)
   {
      auto path = directory / name;
      std::ofstream(path) << value;
      return path.string();
   };
   auto expect_error = [&](const std::function<void()>& action)
   {
      bool failed = false;
      try
      {
         action();
      }
      catch(const std::exception&)
      {
         failed = true;
      }
      CHECK(failed);
      ++checks;
   };
   RamulatorConfigInputs in;
   in.library = library;
   in.output = directory;
   in.profile = "alveo-u55c";
   const auto first = resolve_ramulator_config(in);
   CHECK((first.delay_fs == std::array<uint64_t, 4>{{10'000'000, 10'000'000, 10'000'000, 10'000'000}}));
   ++checks;
   pugi::xml_document initial_report;
   initial_report.load_file((directory / "memory-model/resolved-memory-model.xml").c_str());
   const auto initial_resolved = initial_report.document_element().child("resolved");
   CHECK(initial_resolved.attribute("transport_period_fs").as_ullong() == 1'000'000);
   CHECK(initial_resolved.child("delay").attribute("cycles").as_uint() == 10);
   ++checks;
   const std::string baseline_hash = initial_report.document_element().child("ramulator_model").attribute("sha256").value();
   if(baseline_hash.size() != 64) throw std::runtime_error("Missing model SHA-256");
   ++checks;
   if(ramulator_sha256("") != "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" ||
      ramulator_sha256("abc") != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" ||
      ramulator_sha256(std::string(1000000, 'a')) != "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0")
      throw std::runtime_error("SHA-256 known-answer test failed");
   ++checks;
   auto native = YAML::LoadFile(first.configuration.string());
   CHECK(native["memory_system"]["controllers"].size() == 16);
   ++checks;
   const auto template_before = YAML::Dump(YAML::LoadFile((library / "configs/boards/alveo-u55c.yaml").string()));
   in.clock_period_ns = 5;
   CHECK(resolve_ramulator_config(in).delay_fs[0] == 5'000'000);
   ++checks;
   in.clock_period_ns = 10;
   auto probe = write(
       "probe.xml",
       R"(<ramulator_configuration schema_version="1"><delay_ns read_forward="30" write_forward="30.000001" read_return="0" write_return="11"/></ramulator_configuration>)");
   in.imports = {probe};
   CHECK((resolve_ramulator_config(in).delay_fs == std::array<uint64_t, 4>{{30'000'000, 30'000'001, 0, 11'000'000}}));
   ++checks;
   in.imports = {write(
       "fractional-fs.xml",
       R"(<ramulator_configuration schema_version="1"><delay_ns read_forward="30.000000000001" write_forward="0.0000001" read_return="10.1"/></ramulator_configuration>)")};
   CHECK((resolve_ramulator_config(in).delay_fs == std::array<uint64_t, 4>{{30'000'001, 1, 10'100'000, 10'000'000}}));
   pugi::xml_document fractional_report;
   CHECK(fractional_report.load_file((directory / "memory-model/resolved-memory-model.xml").c_str()));
   const auto fractional_forward = fractional_report.document_element().child("resolved").child("delay");
   CHECK(fractional_forward.attribute("cycles").as_uint() == 31);
   CHECK(fractional_forward.attribute("represented_fs").as_ullong() == 31'000'000);
   ++checks;
   auto discovery = write("discovery.yaml", "memory_system:\n  channel_mapper:\n    interleave_bits: 2\n");
   in.imports = {probe, discovery};
   auto both = resolve_ramulator_config(in);
   CHECK(both.delay_fs[0] == 30'000'000);
   ++checks;
   native = YAML::LoadFile(both.configuration.string());
   CHECK(native["memory_system"]["channel_mapper"]["interleave_bits"].as<int>() == 2);
   ++checks;
   in.imports = {discovery};
   CHECK(resolve_ramulator_config(in).delay_fs[0] == 10'000'000);
   ++checks;
   CHECK(template_before == YAML::Dump(YAML::LoadFile((library / "configs/boards/alveo-u55c.yaml").string())));
   ++checks;
   auto partial =
       write("partial.xml",
             R"(<ramulator_configuration schema_version="1"><delay_ns read_forward="25"/></ramulator_configuration>)");
   in.imports = {partial};
   CHECK((resolve_ramulator_config(in).delay_fs ==
          std::array<uint64_t, 4>{{25'000'000, 10'000'000, 10'000'000, 10'000'000}}));
   ++checks;
   auto switch_file = write(
       "switch.xml",
       R"(<ramulator_configuration schema_version="1"><hbm_switch enabled="true" read_correction_ns="20" write_correction_ns="30"/></ramulator_configuration>)");
   in.imports = {switch_file};
   CHECK((resolve_ramulator_config(in).delay_fs ==
          std::array<uint64_t, 4>{{10'000'000, 10'000'000, 30'000'000, 40'000'000}}));
   ++checks;
   for(const auto& xml :
       {R"(<ramulator_configuration schema_version="2"/>)",
        R"(<ramulator_configuration schema_version="1"><unknown/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1"><delay_ns read_foward="5"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1"><delay_ns read_forward="-1"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1"><delay_ns read_forward="nan"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1"><delay_ns read_forward="1e100"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1"><hbm_switch enabled="true"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1"><identity board_model="another-board"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1" profile="another-board"/>)",
        R"(<ramulator_configuration schema_version="1" status="calibrated"/>)",
        R"(<ramulator_configuration schema_version="1"><clocks_hz accelerator="200000000"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1"><clocks_hz dram="500000000"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1"><ramulator><set path="/unknown" value="1"/></ramulator></ramulator_configuration>)"})
   {
      in.imports = {write("invalid.xml", xml)};
      expect_error([&] { resolve_ramulator_config(in); });
   }
   in.imports = {probe, partial};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports = {write("cycle.yaml", "!include cycle.yaml\n")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports = {write("alias-cycle.yaml", "memory_system: &loop {loop: *loop}\n")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports = {write("duplicate.yaml", "memory_system: {clock_ratio: 1, clock_ratio: 2}\n")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports = {write("metadata.yaml", "bambu: forbidden\n")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports.clear();
   in.profile = "missing-board";
   expect_error([&] { resolve_ramulator_config(in); });
   in.profile.clear();
   in.imports.clear();
   const auto generic = resolve_ramulator_config(in);
   CHECK(generic.configuration.empty());
   CHECK(generic.delay_fs == first.delay_fs);
   ++checks;
   in.profile = "alveo-u55c";
   in.imports = {write(
       "override.xml",
       R"(<ramulator_configuration schema_version="1"><ramulator><set path="/memory_system/controllers/0/row_policy/impl" value="ClosedCAP"/></ramulator></ramulator_configuration>)")};
   native = YAML::LoadFile(resolve_ramulator_config(in).configuration.string());
   CHECK(native["memory_system"]["controllers"][0]["row_policy"]["impl"].as<std::string>() == "ClosedCAP");
   CHECK(native["memory_system"]["controllers"][1]["row_policy"]["impl"].as<std::string>() == "Open");
   ++checks;
   in.imports = {write(
       "invalid-disabled-switch.xml",
       R"(<ramulator_configuration schema_version="1"><hbm_switch enabled="false" read_correction_ns="-1"/></ramulator_configuration>)")};
   expect_error([&] { resolve_ramulator_config(in); });
   std::string qualified =
       R"(<ramulator_configuration schema_version="1" status="calibrated" profile="alveo-u55c">
     <identity board_model="alveo-u55c" fpga_speed_grade="example-fpga" dram_model="example-part" dram_speed_grade="example-memory" configuration_id="measured"/>
     <clocks_hz accelerator="100000000" axi_frontend="100000000" dram="1000000000"/>
     <delay_ns read_forward="12.5" write_forward="20" read_return="30" write_return="40"/>
     <controller_configuration><mode b="2" a="1"/><policy value="open"/></controller_configuration>
   </ramulator_configuration>)";
   in.imports.clear();
   // A calibrated record needs an explicit binding; a well-formed wrong
   // digest downgrades validation, including for a user-supplied YAML path.
   in.calibration = write("missing-model-binding.xml", qualified);
   bool missing_failed = false;
   try { resolve_ramulator_config(in); }
   catch(const std::runtime_error& error)
   {
      missing_failed = std::string(error.what()).find("requires ramulator_model sha256") != std::string::npos;
   }
   if(!missing_failed) throw std::runtime_error("Unbound calibration accepted");
   ++checks;
   in.calibration.clear();
   in.imports = {write("unbound-probe.xml", qualified)};
   missing_failed = false;
   try { resolve_ramulator_config(in); }
   catch(const std::runtime_error& error)
   {
      missing_failed = std::string(error.what()).find("requires ramulator_model sha256") != std::string::npos;
   }
   if(!missing_failed) throw std::runtime_error("Probe inherited a binding from the base record");
   ++checks;
   in.imports.clear();
   qualified.insert(qualified.find("<identity"), "<ramulator_model sha256=\"" + baseline_hash + "\"/>");
   in.calibration = write("qualified.xml", qualified);
   const std::array<uint64_t, 4> qualified_delay_fs{{12'500'000, 20'000'000, 30'000'000, 40'000'000}};
   CHECK(resolve_ramulator_config(in).delay_fs == qualified_delay_fs);
   ++checks;
   pugi::xml_document qualified_report;
   qualified_report.load_file((directory / "memory-model/resolved-memory-model.xml").c_str());
   CHECK(qualified_report.document_element()
              .child("resolved")
              .child("selection_key")
              .child("identity")
              .attribute("fpga_speed_grade")
              .as_string() == std::string("example-fpga"));
   ++checks;
   auto digest_warning = [&](const std::string& expected_message)
   {
      std::ostringstream warnings;
      auto* previous = std::cerr.rdbuf(warnings.rdbuf());
      RamulatorResolvedConfig result;
      try { result = resolve_ramulator_config(in); }
      catch(...) { std::cerr.rdbuf(previous); throw; }
      std::cerr.rdbuf(previous);
      if(result.status != "not_validated" || warnings.str().find("Warning:") == std::string::npos ||
         warnings.str().find(expected_message) == std::string::npos ||
         result.delay_fs != qualified_delay_fs ||
         !fs::is_regular_file(result.configuration))
         throw std::runtime_error("Expected model binding warning with retained latencies: " + expected_message);
      pugi::xml_document report;
      report.load_file((directory / "memory-model/resolved-memory-model.xml").c_str());
      if(std::string(report.document_element().attribute("status").value()) != "not_validated" ||
         std::string(report.document_element().child("resolved").attribute("status").value()) != "not_validated" ||
         !report.document_element().child("resolved").child("ramulator_model").attribute("previous_sha256"))
         throw std::runtime_error("Model mismatch validation state is missing from report");
      ++checks;
   };
   auto wrong_binding = qualified;
   wrong_binding.replace(wrong_binding.find(baseline_hash), baseline_hash.size(), std::string(64, '0'));
   in.calibration = write("wrong-model-binding.xml", wrong_binding);
   digest_warning("SHA-256 mismatch");
   in.calibration = write("qualified.xml", qualified);
   auto user_model = YAML::LoadFile((library / "configs/boards/alveo-u55c.yaml").string());
   user_model["memory_system"]["controllers"][0]["read_buffer_size"] = 31;
   in.profile = write("user-model.yaml", YAML::Dump(user_model));
   digest_warning("SHA-256 mismatch");
   in.profile = "alveo-u55c";
   // A new calibrated probe must bind the final result after discovery merging.
   in.imports = {write("hash-discovery.yaml", "memory_system: {channel_mapper: {interleave_bits: 1}}"),
                 write("hash-probe.xml", qualified)};
   digest_warning("SHA-256 mismatch");
   in.calibration.clear();
   in.imports.resize(1); // Resolve discovery experimentally to obtain its model key.
   resolve_ramulator_config(in);
   pugi::xml_document discovered_report;
   discovered_report.load_file((directory / "memory-model/resolved-memory-model.xml").c_str());
   const std::string discovered_hash =
       discovered_report.document_element().child("ramulator_model").attribute("sha256").value();
   auto discovered_calibration = qualified;
   discovered_calibration.replace(discovered_calibration.find(baseline_hash), baseline_hash.size(), discovered_hash);
   in.calibration = write("qualified.xml", qualified);
   in.imports.push_back(write("bound-discovery-probe.xml", discovered_calibration));
   if(resolve_ramulator_config(in).status != "calibrated")
      throw std::runtime_error("Matching final discovery model binding rejected");
   ++checks;
   in.imports.clear();
   // Reverse map insertion order and change formatting/comments.
   std::function<YAML::Node(const YAML::Node&)> reorder = [&](const YAML::Node& node)
   {
      YAML::Node result;
      if(node.IsMap())
      {
         result = YAML::Node(YAML::NodeType::Map);
         std::vector<std::pair<std::string, YAML::Node>> entries;
         for(auto entry : node) entries.emplace_back(entry.first.as<std::string>(), entry.second);
         for(auto entry = entries.rbegin(); entry != entries.rend(); ++entry)
            result[entry->first] = reorder(entry->second);
      }
      else if(node.IsSequence())
      {
         result = YAML::Node(YAML::NodeType::Sequence);
         for(auto entry : node) result.push_back(reorder(entry));
      }
      else result = YAML::Clone(node);
      return result;
   };
   const auto original_model = YAML::LoadFile((library / "configs/boards/alveo-u55c.yaml").string());
   in.profile = write("reformatted-model.yaml", "# formatting is not model identity\n" + YAML::Dump(reorder(original_model)));
   if(resolve_ramulator_config(in).status != "calibrated")
      throw std::runtime_error("Formatting changed model SHA-256");
   ++checks;
   auto reordered_list = YAML::Clone(original_model);
   auto timing_list = reordered_list["memory_system"]["controllers"][0]["dram"]["timing"];
   const auto first_timing = timing_list[0].as<std::string>();
   timing_list[0] = timing_list[1].as<std::string>();
   timing_list[1] = first_timing;
   in.profile = write("reordered-timing.yaml", YAML::Dump(reordered_list));
   digest_warning("SHA-256 mismatch");
   in.profile = "alveo-u55c";
   const auto axi_key = [&]()
   {
      pugi::xml_document report;
      if(!report.load_file((directory / "memory-model/resolved-memory-model.xml").c_str()))
         throw std::runtime_error("Missing calibration report");
      return std::string(report.document_element().child("resolved").child("selection_key")
                             .child("clocks_hz").attribute("axi_frontend").value());
   };
   if(axi_key() != "100000000") throw std::runtime_error("Missing AXI frequency in calibration key");
   ++checks;
   in.imports = {write(
       "same-axi-clock.xml",
       R"(<ramulator_configuration schema_version="1"><clocks_hz axi_frontend="1e8"/></ramulator_configuration>)")};
   const auto same_axi = resolve_ramulator_config(in);
   if(same_axi.status != "calibrated" || axi_key() != "100000000")
      throw std::runtime_error("Equivalent AXI frequencies changed calibration key");
   ++checks;
   // Changing only the frequency must not reuse a previously calibrated delay.
   for(const auto& overlay :
       {R"(<ramulator_configuration schema_version="1"><clocks_hz axi_frontend="225000000"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1" status="calibrated"><clocks_hz axi_frontend="225000000"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1" status="calibrated"><clocks_hz accelerator="100000000" axi_frontend="225000000" dram="1000000000"/><delay_ns read_forward="10" write_forward="20" read_return="30"/></ramulator_configuration>)",
        R"(<ramulator_configuration schema_version="1" status="calibrated"><clocks_hz axi_frontend="225000000"/><delay_ns read_forward="10" write_forward="20" read_return="30" write_return="40"/></ramulator_configuration>)"})
   {
      std::string clock_overlay = overlay;
      if(clock_overlay.find(R"(status="calibrated")") != std::string::npos)
         clock_overlay.insert(clock_overlay.find('>') + 1,
                              "<ramulator_model sha256=\"" + baseline_hash + "\"/>");
      in.imports = {write("changed-axi-clock.xml", clock_overlay)};
      bool failed = false;
      try { resolve_ramulator_config(in); }
      catch(const std::runtime_error& error)
      {
         failed = std::string(error.what()).find("AXI frontend frequency") != std::string::npos;
      }
      if(!failed) throw std::runtime_error("Mismatched AXI frequency accepted without a complete new probe");
      ++checks;
   }
   auto requalified = qualified;
   requalified.replace(requalified.find(R"(axi_frontend="100000000")"),
                       std::string(R"(axi_frontend="100000000")").size(), R"(axi_frontend="225000000")");
   requalified.replace(requalified.find(R"(read_forward="12.5")"),
                       std::string(R"(read_forward="12.5")").size(), R"(read_forward="25")");
   in.imports = {write("new-axi-probe.xml", requalified)};
   const auto new_axi = resolve_ramulator_config(in);
   if(new_axi.status != "calibrated" || new_axi.delay_fs[0] != 25'000'000 || axi_key() != "225000000")
      throw std::runtime_error("Complete probe for new AXI frequency was not selected");
   ++checks;
   in.calibration = write("new-axi-calibration.xml", requalified);
   in.imports.clear();
   const auto selected_axi = resolve_ramulator_config(in);
   if(selected_axi.status != "calibrated" || axi_key() != "225000000")
      throw std::runtime_error("Explicit configuration did not select its AXI frequency");
   ++checks;
   in.calibration = write("qualified.xml", qualified);
   in.imports = {write(
       "reordered.xml",
       R"(<ramulator_configuration schema_version="1"><controller_configuration><policy value="open"/><mode a="1" b="2"/></controller_configuration><delay_ns read_return="31"/></ramulator_configuration>)")};
   CHECK(resolve_ramulator_config(in).delay_fs[2] == 31'000'000);
   ++checks;
   // An overlay that changes an effective delay without qualifying it keeps
   // the value only as an estimate. Equal values keep the qualification.
   const auto report_status = [&]()
   {
      pugi::xml_document report;
      if(!report.load_file((directory / "memory-model/resolved-memory-model.xml").c_str()))
         throw std::runtime_error("Missing calibration report");
      return std::string(report.document_element().attribute("status").value()) + "/" +
             report.document_element().child("resolved").attribute("status").value();
   };
   for(const auto& overlay :
       {std::make_pair(R"(<delay_ns read_forward="80"/>)",
                       std::array<uint64_t, 4>{{80'000'000, 20'000'000, 30'000'000, 40'000'000}}),
        std::make_pair(R"(<delay_ns write_return="40.000001"/>)",
                       std::array<uint64_t, 4>{{12'500'000, 20'000'000, 30'000'000, 40'000'001}}),
        std::make_pair(R"(<hbm_switch enabled="true" read_correction_ns="90" write_correction_ns="0"/>)",
                       std::array<uint64_t, 4>{{12'500'000, 20'000'000, 120'000'000, 40'000'000}})})
   {
      in.imports = {write("unqualified-delay.xml", std::string(R"(<ramulator_configuration schema_version="1">)") +
                                                       overlay.first + "</ramulator_configuration>")};
      const auto estimate = resolve_ramulator_config(in);
      if(estimate.status != "experimental" || estimate.delay_fs != overlay.second ||
         report_status() != "experimental/experimental")
         throw std::runtime_error(std::string("Unqualified delay change kept its calibration: ") + overlay.first);
      ++checks;
   }
   for(const auto* overlay :
       {R"(<delay_ns read_forward="12.50" read_return="3e1"/>)",
        R"(<hbm_switch enabled="false" read_correction_ns="90" write_correction_ns="90"/>)",
        R"(<hbm_switch enabled="true" read_correction_ns="0" write_correction_ns="0.0"/>)"})
   {
      in.imports = {write("equal-delay.xml", std::string(R"(<ramulator_configuration schema_version="1">)") +
                                                 overlay + "</ramulator_configuration>")};
      const auto equal = resolve_ramulator_config(in);
      if(equal.status != "calibrated" || equal.delay_fs != qualified_delay_fs ||
         report_status() != "calibrated/calibrated")
         throw std::runtime_error(std::string("Numerically equal delay lost its calibration: ") + overlay);
      ++checks;
   }
   // A probe that lowers the status itself keeps it: the delay change must not
   // turn not_validated into experimental.
   in.imports = {write("not-validated-delay.xml",
                       R"(<ramulator_configuration schema_version="1" status="not_validated">)"
                       R"(<delay_ns read_forward="80"/></ramulator_configuration>)")};
   const auto not_validated_delay = resolve_ramulator_config(in);
   if(not_validated_delay.status != "not_validated" || not_validated_delay.delay_fs[0] != 80'000'000 ||
      report_status() != "not_validated/not_validated")
      throw std::runtime_error("Delay overlay replaced an explicit not_validated status: " +
                               not_validated_delay.status + " " + report_status());
   ++checks;
   in.imports = {write("qualified-delay.xml", R"(<ramulator_configuration schema_version="1" status="calibrated">)"
                                              "<ramulator_model sha256=\"" +
                                                  baseline_hash +
                                                  R"("/><delay_ns read_forward="80"/></ramulator_configuration>)")};
   const auto requalified_delay = resolve_ramulator_config(in);
   if(requalified_delay.status != "calibrated" || requalified_delay.delay_fs[0] != 80'000'000)
      throw std::runtime_error("Explicitly calibrated delay overlay was not qualified");
   ++checks;
   in.imports = {write(
       "changed.xml",
       R"(<ramulator_configuration schema_version="1"><controller_configuration><mode a="2"/></controller_configuration></ramulator_configuration>)")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports = {write(
       "identity-change.xml",
       R"(<ramulator_configuration schema_version="1"><identity fpga_speed_grade="other"/></ramulator_configuration>)")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports.clear();
   in.calibration.clear();
   in.profile = "alveo-u250";
   in.imports = {write(
       "ddr-clock.xml",
       R"(<ramulator_configuration schema_version="1"><clocks_hz dram="1200000000"/></ramulator_configuration>)")};
   CHECK(resolve_ramulator_config(in).delay_fs[0] == 10'000'000);
   ++checks;
   in.imports.clear();
   in.clock_period_ns = 3.333333333333;
   CHECK(resolve_ramulator_config(in).delay_fs[0] == 3'333'333);
   ++checks;
   in.clock_period_ns = 10;
   in.profile.clear();
   in.calibration = write("qualified.xml", qualified);
   CHECK(resolve_ramulator_config(in).delay_fs[0] == 12'500'000);
   ++checks;
   in.calibration.clear();
   in.imports = {(library / "calibrations/examples/probe.xml").string()};
   CHECK(resolve_ramulator_config(in).delay_fs[0] == 10'000'000);
   ++checks;
   in.profile.clear();
   in.calibration.clear();
   in.imports = {write(
       "identity-only.xml",
       R"(<ramulator_configuration schema_version="1"><identity board_model="alveo-u55c"/></ramulator_configuration>)")};
   CHECK(resolve_ramulator_config(in).delay_fs[0] == 10'000'000);
   ++checks;
   in.calibration = write("qualified.xml", qualified);
   in.imports = {write("changed-discovery.yaml", "memory_system:\n  channel_mapper: {interleave_bits: 1}\n")};
   const auto changed = resolve_ramulator_config(in);
   CHECK(changed.status == "not_validated" && changed.delay_fs[0] == 12'500'000);
   ++checks;
   auto empty_configuration = qualified;
   const auto raw_start = empty_configuration.find("<controller_configuration>");
   const auto raw_end = empty_configuration.find("</controller_configuration>", raw_start) +
                        std::string("</controller_configuration>").size();
   empty_configuration.replace(raw_start, raw_end - raw_start, "<controller_configuration/>");
   in.profile.clear();
   in.imports.clear();
   in.calibration = write("empty-calibrated.xml", empty_configuration);
   expect_error([&] { resolve_ramulator_config(in); });
   in.calibration.clear();
   in.profile = "alveo-u55c";
   in.imports = {write(
       "provenance.xml",
       R"(<ramulator_configuration schema_version="1"><provenance><note>Imported evidence text</note></provenance></ramulator_configuration>)")};
   resolve_ramulator_config(in);
   pugi::xml_document evidence;
   evidence.load_file((directory / "memory-model/resolved-memory-model.xml").c_str());
   CHECK(evidence.document_element().child("provenance").child("note").text().as_string() ==
          std::string("Imported evidence text"));
   ++checks;
   in.calibration = write("qualified.xml", qualified);
   in.imports = {write(
       "changed-policy.xml",
       R"(<ramulator_configuration schema_version="1"><ramulator><set path="/memory_system/controllers/0/row_policy/impl" value="ClosedCAP"/></ramulator></ramulator_configuration>)")};
   CHECK(resolve_ramulator_config(in).status == "not_validated");
   ++checks;
   in.imports = {write(
       "unmeasured-policy.xml",
       R"(<ramulator_configuration schema_version="1" status="calibrated"><ramulator><set path="/memory_system/controllers/0/row_policy/impl" value="ClosedCAP"/></ramulator></ramulator_configuration>)")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.calibration.clear();
   in.profile = "alveo-u55c";
   in.imports = {write(
       "clock-owner.xml",
       R"(<ramulator_configuration schema_version="1"><ramulator><set path="/memory_system/clock_ratio" value="3"/></ramulator></ramulator_configuration>)")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports = {write(
       "frontend-owner.xml",
       R"(<ramulator_configuration schema_version="1"><ramulator><set path="/frontend/impl" value="SimpleO3"/></ramulator></ramulator_configuration>)")};
   expect_error([&] { resolve_ramulator_config(in); });
   in.imports = {write(
       "controller-default.xml",
       R"(<ramulator_configuration schema_version="1"><ramulator><set path="/memory_system/controllers/0/read_buffer_size" value="8"/></ramulator></ramulator_configuration>)")};
   const auto defaults = YAML::LoadFile(resolve_ramulator_config(in).configuration.string());
   CHECK(defaults["memory_system"]["controllers"][0]["read_buffer_size"].as<int>() == 8);
   CHECK(defaults["memory_system"]["controllers"][1]["read_buffer_size"].as<int>() == 32);
   ++checks;
   // Keep alias isolation covered even when upstream serializes controllers separately.
   auto aliased = YAML::LoadFile((library / "configs/boards/alveo-u55c.yaml").string());
   aliased["memory_system"]["controllers"][1] = aliased["memory_system"]["controllers"][0];
   CHECK(aliased["memory_system"]["controllers"][1].is(aliased["memory_system"]["controllers"][0]));
   in.imports.insert(in.imports.begin(), write("aliased-controller.yaml", YAML::Dump(aliased)));
   const auto isolated = YAML::LoadFile(resolve_ramulator_config(in).configuration.string());
   CHECK(isolated["memory_system"]["controllers"][0]["read_buffer_size"].as<int>() == 8);
   CHECK(isolated["memory_system"]["controllers"][1]["read_buffer_size"].as<int>() == 32);
   ++checks;
   in.imports = {write("exact-decimal.xml",
                       "<ramulator_configuration schema_version=\"1\"><delay_ns read_forward=\"10." +
                           std::string(100, '0') + "1\"/></ramulator_configuration>")};
   CHECK(resolve_ramulator_config(in).delay_fs[0] == 10'000'001);
   ++checks;
   in.imports = {write(
       "exact-switch.xml",
       R"(<ramulator_configuration schema_version="1"><hbm_switch enabled="true" read_correction_ns="1e-100" write_correction_ns="0"/></ramulator_configuration>)")};
   CHECK(resolve_ramulator_config(in).delay_fs[2] == 10'000'001);
   ++checks;
   in.imports = {write("exact-switch-sum.xml",
                       "<ramulator_configuration schema_version=\"1\"><delay_ns read_return=\"9." +
                           std::string(100, '9') +
                           "\"/><hbm_switch enabled=\"true\" read_correction_ns=\"1e-100\" "
                           "write_correction_ns=\"0\"/></ramulator_configuration>")};
   CHECK(resolve_ramulator_config(in).delay_fs[2] == 10'000'000);
   ++checks;
   std::cout << "PASS Ramulator configuration contracts: " << checks << " checks\n";
}
catch(const std::exception& error)
{
   std::cerr << "FAIL Ramulator configuration contracts: " << error.what() << '\n';
   return EXIT_FAILURE;
}
