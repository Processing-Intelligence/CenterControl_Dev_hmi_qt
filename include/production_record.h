/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

/**
 * @file
 * @brief Production record management for MES integration.
 */
#ifndef __WOLIF_CENTER_CONTROL_PRODUCTION_RECORD_H__
#define __WOLIF_CENTER_CONTROL_PRODUCTION_RECORD_H__

#include <nlohmann/json.hpp>
#include "Event/event_bus.h"
#include "Event/events.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <functional>

// Global callback: refresh UI table when new record arrives
extern std::function<void()> g_refreshProductionTable;

namespace wolif {
namespace production {

/**
 * @brief Single production record entry - structured for AI learning (input-process-output).
 */
struct ProductionRecord {
    // === META ===
    std::string id;             ///< Unique record ID

    // === INPUT (what was fed in) ===
    std::string part_no;         ///< Workpiece part number
    std::string operator_name;   ///< Operator name
    std::string process_name;    ///< Process/unit name (e.g. "grind", "cut")
    nlohmann::ordered_json process_params;  ///< Process parameters: program number, tool id, etc.
    std::string input_time;      ///< When the job was submitted

    // === PROCESS (what happened during execution) ===
    nlohmann::ordered_json process_sequence;  ///< Ordered list of process steps executed
    nlohmann::ordered_json step_durations;    ///< Duration per step
    nlohmann::ordered_json process_data;     ///< Key process data: pressure, speed, scan results, etc.
    nlohmann::ordered_json warnings;          ///< Warnings/interruptions during process
    int total_duration_sec = 0;              ///< Total process duration

    // === OUTPUT/RESULT (what came out) ===
    bool success = false;        ///< Final result: success or failure
    std::string error_code;      ///< Error code if failed
    std::string error_msg;       ///< Human-readable error message
    nlohmann::ordered_json quality_result;    ///< Quality metrics: precision, roughness, etc.
    nlohmann::ordered_json tool_state;        ///< Tool wear/state after process
    std::string finish_time;     ///< When the process finished
    std::string remark;          ///< Manual remark

    /// Serialize to JSON
    nlohmann::ordered_json ToJson() const {
        nlohmann::ordered_json j;
        j["id"] = id;
        // Input
        j["input"]["part_no"] = part_no;
        j["input"]["operator"] = operator_name;
        j["input"]["process_name"] = process_name;
        j["input"]["params"] = process_params;
        j["input"]["time"] = input_time;
        // Process
        j["process"]["sequence"] = process_sequence;
        j["process"]["step_durations"] = step_durations;
        j["process"]["data"] = process_data;
        j["process"]["warnings"] = warnings;
        j["process"]["total_duration_sec"] = total_duration_sec;
        // Output
        j["output"]["success"] = success;
        j["output"]["error_code"] = error_code;
        j["output"]["error_msg"] = error_msg;
        j["output"]["quality"] = quality_result;
        j["output"]["tool_state"] = tool_state;
        j["output"]["finish_time"] = finish_time;
        j["output"]["remark"] = remark;
        return j;
    }

    /// Deserialize from JSON
    static ProductionRecord FromJson(const nlohmann::ordered_json& j) {
        ProductionRecord r;
        r.id = j.value("id", "");
        // Input
        if (j.contains("input")) {
            r.part_no = j["input"].value("part_no", "");
            r.operator_name = j["input"].value("operator", "");
            r.process_name = j["input"].value("process_name", "");
            r.process_params = j["input"].value("params", nlohmann::ordered_json::object());
            r.input_time = j["input"].value("time", "");
        }
        // Process
        if (j.contains("process")) {
            r.process_sequence = j["process"].value("sequence", nlohmann::ordered_json::array());
            r.step_durations = j["process"].value("step_durations", nlohmann::ordered_json::object());
            r.process_data = j["process"].value("data", nlohmann::ordered_json::object());
            r.warnings = j["process"].value("warnings", nlohmann::ordered_json::array());
            r.total_duration_sec = j["process"].value("total_duration_sec", 0);
        }
        // Output
        if (j.contains("output")) {
            r.success = j["output"].value("success", false);
            r.error_code = j["output"].value("error_code", "");
            r.error_msg = j["output"].value("error_msg", "");
            r.quality_result = j["output"].value("quality", nlohmann::ordered_json::object());
            r.tool_state = j["output"].value("tool_state", nlohmann::ordered_json::object());
            r.finish_time = j["output"].value("finish_time", "");
            r.remark = j["output"].value("remark", "");
        }
        return r;
    }
};

/**
 * @brief Production record manager - singleton, thread-safe.
 */
class ProductionRecordManager {
public:
    static ProductionRecordManager& instance() {
        static ProductionRecordManager inst;
        return inst;
    }

    /// Add a new record, returns the generated record ID
    std::string AddRecord(const ProductionRecord& rec) {
        std::lock_guard<std::mutex> lk(mtx_);
        ProductionRecord r = rec;
        if (r.id.empty()) {
            r.id = GenerateId();
        }
        records_.push_back(r);
        SaveToFile();
        return r.id;
    }

    /// Get all records (copy)
    std::vector<ProductionRecord> GetAllRecords() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return records_;
    }

    /// Clear all records
    void ClearAll() {
        std::lock_guard<std::mutex> lk(mtx_);
        records_.clear();
        SaveToFile();
    }

    /// Delete record by index
    void DeleteRecord(int index) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (index >= 0 && index < (int)records_.size()) {
            records_.erase(records_.begin() + index);
            SaveToFile();
        }
    }

    /// Save to default JSON file
    void SaveToFile(const std::string& path = "./production_records.json") const {
        nlohmann::ordered_json j;
        j["records"] = nlohmann::ordered_json::array();
        for (const auto& r : records_) {
            j["records"].push_back(r.ToJson());
        }
        std::ofstream f(path);
        if (f.is_open()) {
            f << j.dump(2);
        }
    }

    /// Load from JSON file
    void LoadFromFile(const std::string& path = "./production_records.json") {
        std::lock_guard<std::mutex> lk(mtx_);
        std::ifstream f(path);
        if (!f.is_open()) return;
        try {
            nlohmann::ordered_json j;
            f >> j;
            records_.clear();
            if (j.contains("records")) {
                for (const auto& item : j["records"]) {
                    records_.push_back(ProductionRecord::FromJson(item));
                }
            }
        } catch (...) {
            // ignore corrupt file
        }
    }

    /// Export to CSV (AI-learning friendly: flat columns for ML)
    void ExportToCSV(const std::string& path = "./production_records.csv") const {
        std::lock_guard<std::mutex> lk(mtx_);
        std::ofstream f(path);
        if (!f.is_open()) return;
        // Flat header for ML: id, input_*, process_*, output_*
        f << "id,"
          << "input_part_no,input_operator,input_process,input_time,"
          << "process_duration_sec,process_steps_count,"
          << "output_success,output_error_code,output_finish_time,output_remark\n";

        for (const auto& r : records_) {
            f << r.id << ","
              << r.part_no << ","
              << r.operator_name << ","
              << r.process_name << ","
              << "\"" << r.input_time << "\","
              << r.total_duration_sec << ","
              << r.process_sequence.size() << ","
              << (r.success ? "1" : "0") << ","
              << r.error_code << ","
              << "\"" << r.finish_time << "\","
              << "\"" << r.remark << "\"\n";
        }
    }

    /// Get current timestamp string
    static std::string NowString() {
        auto t = std::time(nullptr);
        auto tm = *std::localtime(&t);
        std::ostringstream oss;
        oss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
        return oss.str();
    }

    /// @brief Register a callback invoked whenever a new record is appended
    ///        (via AddRecord or via the process.all.finished event).
    /// The UI sets this to refresh the production table. The callback may fire
    /// on the EventBus worker thread; the UI must marshal to the GUI thread.
    void SetOnRecordAdded(std::function<void()> cb) {
        onRecordAdded_ = std::move(cb);
    }

private:
    ProductionRecordManager() {
        LoadFromFile();
        // Subscribe to process.all.finished: build a MES record from the event
        // payload, append it, then notify the UI to refresh the table.
        processSub_ = wolif::event::EventBus::instance().subscribe<wolif::event::ProcessFinishedEvent>(
            wolif::event::topic::kProcessAllFinished,
            [](const wolif::event::ProcessFinishedEvent& ev) {
                std::cout << "[Production] Received process.all.finished: "
                          << ev.process_name << " success=" << ev.success
                          << " duration=" << ev.total_duration_sec << "s" << std::endl;
                auto& mgr = instance();
                mgr.AddAutoRecord(ev);
                // Notify UI (may be called on EventBus worker thread; the UI
                // callback itself is responsible for marshalling to GUI thread).
                if (mgr.onRecordAdded_) mgr.onRecordAdded_();
                if (g_refreshProductionTable) g_refreshProductionTable();
            });
        std::cout << "[Production] Record manager subscribed to process.all.finished" << std::endl;
    }

    /// Build a ProductionRecord from a ProcessFinishedEvent and append it.
    void AddAutoRecord(const wolif::event::ProcessFinishedEvent& ev) {
        ProductionRecord rec;
        rec.input_time = NowString();
        rec.finish_time = rec.input_time;
        rec.part_no = ev.part_no.empty() ? "AUTO-PART" : ev.part_no;
        rec.process_name = ev.process_name.empty() ? "完整工艺流程" : ev.process_name;
        rec.operator_name = ev.operator_name.empty() ? "操作员" : ev.operator_name;
        rec.success = ev.success;
        rec.error_code = ev.error_code;
        rec.error_msg = ev.error_msg;
        rec.total_duration_sec = ev.total_duration_sec;
        if (ev.sequence.empty()) {
            rec.process_sequence = nlohmann::ordered_json::array({rec.process_name});
        } else {
            nlohmann::ordered_json seq = nlohmann::ordered_json::array();
            for (const auto& s : ev.sequence) seq.push_back(s);
            rec.process_sequence = std::move(seq);
        }
        rec.remark = ev.success ? "工艺执行成功（事件驱动）"
                                : ("工艺执行失败：" + ev.error_msg);
        AddRecord(rec);
    }

    std::function<void()> onRecordAdded_;
    wolif::event::SubscriptionHandle processSub_;

    std::string GenerateId() {
        static int counter = 0;
        counter++;
        auto t = std::time(nullptr);
        return "REC" + std::to_string(t) + "_" + std::to_string(counter);
    }

    mutable std::mutex mtx_;
    std::vector<ProductionRecord> records_;
};

} // namespace production
} // namespace wolif

#endif // __WOLIF_CENTER_CONTROL_PRODUCTION_RECORD_H__
