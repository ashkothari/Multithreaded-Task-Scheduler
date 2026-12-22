#include "scheduler.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <tuple>

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
struct Result { fs::path path; std::uintmax_t size{}; std::size_t words{}, lines{}, matches{}; bool text{true}; std::string error; };
struct Totals { std::vector<Result> files; double seconds{}, wait_ms{}, utilization{}; std::uintmax_t bytes{}; std::size_t words{}, lines{}, matches{}, failed{}; };
struct Options { fs::path input, report{"file_report.html"}, export_path, model{"ml/model_coefficients.csv"}; std::size_t threads{4}; bool sequential{}, duplicates{}, benchmark{}; std::string policy{"priority"}, keyword; std::set<std::string> extensions; };

static std::string lower(std::string s) { for (char& c : s) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
static std::string escape_html(const std::string& s) { std::string o; for(char c:s) { if(c=='&')o+="&amp;"; else if(c=='<')o+="&lt;"; else if(c=='>')o+="&gt;"; else if(c=='\"')o+="&quot;"; else if(c=='\'')o+="&#39;"; else o+=c; } return o; }
static std::string escape_json(const std::string& s) { std::string o="\""; for(unsigned char c:s) { if(c=='\"'||c=='\\'){o+='\\';o+=static_cast<char>(c);} else if(c=='\n')o+="\\n"; else if(c=='\r')o+="\\r"; else if(c=='\t')o+="\\t"; else if(c<32){const char h[]="0123456789abcdef";o+="\\u00";o+=h[c>>4];o+=h[c&15];}else o+=static_cast<char>(c); }return o+'\"'; }
static std::string escape_csv(const std::string& s){std::string o="\"";for(char c:s){if(c=='\"')o+='\"';o+=c;}return o+'\"';}
static Result analyze(const fs::path& p,const std::string& keyword){Result r;r.path=p;std::error_code ec;r.size=fs::file_size(p,ec);if(ec){r.error=ec.message();return r;}std::ifstream f(p,std::ios::binary);if(!f){r.error="cannot open file";return r;}const auto needle=lower(keyword);std::array<char,65536> block{};std::string carry;bool in_word=false;while(f){f.read(block.data(),static_cast<std::streamsize>(block.size()));const auto n=f.gcount();if(n<=0)break;std::string chunk=carry+std::string(block.data(),static_cast<std::size_t>(n));if(chunk.find('\0')!=std::string::npos)r.text=false;for(std::streamsize i=0;i<n;++i){const unsigned char c=static_cast<unsigned char>(block[static_cast<std::size_t>(i)]);if(c=='\n')++r.lines;if(std::isspace(c))in_word=false;else if(!in_word){++r.words;in_word=true;}}
 if(!needle.empty()&&r.text){std::string l=lower(chunk);for(std::size_t pos=0;(pos=l.find(needle,pos))!=std::string::npos;pos+=needle.size())++r.matches;}
 const auto overlap=needle.empty()?std::size_t{0}:needle.size()-1;carry=overlap&&chunk.size()>overlap?chunk.substr(chunk.size()-overlap):overlap?chunk:std::string{};}
 if(f.bad()){r.error="read failed";return r;}if(r.size>0){std::ifstream tail(p,std::ios::binary);tail.seekg(-1,std::ios::end);char c{};tail.get(c);if(!tail){r.error="failed to inspect final byte";return r;}if(c!='\n')++r.lines;}if(!r.text){r.words=0;r.matches=0;}return r;}
static std::uint64_t hash_file(const fs::path& p){std::ifstream f(p,std::ios::binary);std::uint64_t h=1469598103934665603ULL;std::array<char,65536>b{};while(f){f.read(b.data(),static_cast<std::streamsize>(b.size()));for(std::streamsize i=0;i<f.gcount();++i){h^=static_cast<unsigned char>(b[static_cast<std::size_t>(i)]);h*=1099511628211ULL;}}return h;}
static bool equal_files(const fs::path&a,const fs::path&b){std::ifstream x(a,std::ios::binary),y(b,std::ios::binary);std::array<char,65536>p{},q{};while(x&&y){x.read(p.data(),static_cast<std::streamsize>(p.size()));y.read(q.data(),static_cast<std::streamsize>(q.size()));if(x.gcount()!=y.gcount()||!std::equal(p.begin(),p.begin()+x.gcount(),q.begin()))return false;}return x.eof()&&y.eof();}
static Totals process(const Options& options, std::size_t workers, bool sequential) {
    Totals totals;
    const auto begin = Clock::now();
    scheduler::SchedulerConfig config;
    config.worker_count = workers;
    config.model_file = options.model;
    config.policy = options.policy == "fcfs" ? scheduler::SchedulingPolicy::fcfs
        : options.policy == "smallest" ? scheduler::SchedulingPolicy::smallest_input
        : options.policy == "ml-sjf" ? scheduler::SchedulingPolicy::ml_sjf
        : scheduler::SchedulingPolicy::priority;
    config.metrics_file.clear();
    std::unique_ptr<scheduler::Scheduler> pool;
    if (!sequential) pool = std::make_unique<scheduler::Scheduler>(config);

    std::vector<std::future<Result>> pending;
    const std::size_t cap = std::max<std::size_t>(1, workers * 2);
    const auto consume = [&](std::future<Result>& future) { totals.files.push_back(future.get()); };
    std::uint64_t task_id = 1;
    std::error_code error;
    fs::recursive_directory_iterator current(options.input, fs::directory_options::skip_permission_denied, error), end;
    for (; current != end; current.increment(error)) {
        if (error) { error.clear(); continue; }
        std::error_code item_error;
        if (current->is_symlink(item_error) && current->is_directory(item_error)) {
            current.disable_recursion_pending();
            continue;
        }
        if (!current->is_regular_file(item_error)) continue;
        const fs::path path = current->path();
        if (!options.extensions.empty() && !options.extensions.contains(lower(path.extension().string()))) continue;
        if (sequential) {
            totals.files.push_back(analyze(path, options.keyword));
            continue;
        }

        scheduler::Task task;
        task.id = task_id++;
        task.name = "file-analysis";
        task.type = scheduler::WorkloadType::text_processing;
        task.input_path = path;
        task.keyword = options.keyword;
        task.input_size_bytes = fs::file_size(path, item_error);
        if (item_error) task.input_size_bytes = 0;
        pending.push_back(pool->submit(std::move(task), [path, keyword = options.keyword] {
            return analyze(path, keyword);
        }));
        if (pending.size() >= cap) {
            consume(pending.front());
            pending.erase(pending.begin());
        }
    }

    if (pool) {
        pool->shutdown();
        for (auto& future : pending) consume(future);
        pool->wait();
        const auto metrics = pool->metrics();
        for (const auto& metric : metrics) {
            totals.wait_ms += metric.wait_ms;
            totals.utilization += metric.actual_ms;
        }
        if (!metrics.empty()) totals.wait_ms /= static_cast<double>(metrics.size());
    }
    totals.seconds = std::chrono::duration<double>(Clock::now() - begin).count();
    if (pool && totals.seconds > 0)
        totals.utilization = 100.0 * totals.utilization / (1000.0 * totals.seconds * static_cast<double>(pool->worker_count()));
    for (const auto& result : totals.files) {
        if (!result.error.empty()) { ++totals.failed; continue; }
        totals.bytes += result.size;
        totals.words += result.words;
        totals.lines += result.lines;
        totals.matches += result.matches;
    }
    return totals;
}
static std::vector<std::vector<std::size_t>> find_duplicates(const std::vector<Result>&v){std::map<std::uintmax_t,std::vector<std::size_t>> bysize;for(std::size_t i=0;i<v.size();++i)if(v[i].error.empty())bysize[v[i].size].push_back(i);std::vector<std::vector<std::size_t>> groups;for(const auto&[size,ids]:bysize){(void)size;if(ids.size()<2)continue;std::map<std::uint64_t,std::vector<std::size_t>> hashes;for(auto id:ids)hashes[hash_file(v[id].path)].push_back(id);for(const auto&[hash,candidates]:hashes){(void)hash;std::vector<bool>used(candidates.size());for(std::size_t i=0;i<candidates.size();++i)if(!used[i]){std::vector<std::size_t>g{candidates[i]};used[i]=true;for(std::size_t j=i+1;j<candidates.size();++j)if(!used[j]&&equal_files(v[candidates[i]].path,v[candidates[j]].path)){used[j]=true;g.push_back(candidates[j]);}if(g.size()>1)groups.push_back(std::move(g));}}}return groups;}
static bool same_totals(const Totals&a,const Totals&b){if(a.files.size()!=b.files.size()||a.failed!=b.failed||a.bytes!=b.bytes||a.words!=b.words||a.lines!=b.lines||a.matches!=b.matches)return false;std::map<std::string,std::tuple<std::uintmax_t,std::size_t,std::size_t,std::size_t,std::string>> x,y;for(auto&r:a.files)x[r.path.generic_string()]={r.size,r.words,r.lines,r.matches,r.error};for(auto&r:b.files)y[r.path.generic_string()]={r.size,r.words,r.lines,r.matches,r.error};return x==y;}
static void write_report(const Options& o,const Totals& t,const std::vector<std::vector<std::size_t>>& dups) {
    std::ofstream h(o.report);
    if(!h) throw std::runtime_error("cannot write HTML report: "+o.report.string());
    std::map<std::string,std::size_t> types;
    std::uintmax_t recoverable=0;
    for(const auto& r:t.files) if(r.error.empty()) ++types[r.path.extension().empty()?"(no extension)":r.path.extension().string()];
    for(const auto& group:dups) if(!group.empty()) recoverable+=t.files[group.front()].size*(group.size()-1);
    const double throughput=t.seconds>0?static_cast<double>(t.bytes)/1048576.0/t.seconds:0;
    h<<"<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>File Processing Report</title>"
      <<"<style>body{font:16px system-ui,sans-serif;max-width:1050px;margin:2.5rem auto;padding:0 1rem;background:#f6f8fb;color:#172b4d}h1{margin-bottom:.25rem}.sub{color:#52647b}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:12px}.card,section{background:white;border:1px solid #dce4ef;border-radius:12px;padding:16px}.label{color:#52647b;font-size:.9rem}.value{font-size:1.4rem;font-weight:700;margin-top:6px}li{overflow-wrap:anywhere;margin:.3rem 0}table{width:100%;border-collapse:collapse}td,th{text-align:left;padding:7px;border-bottom:1px solid #e4eaf2}</style></head><body>"
      <<"<h1>Parallel File Processing Report</h1><p class=\"sub\">Read-only scan · throughput in MiB/s</p><div class=\"grid\">";
    auto card=[&](const char* label,const auto& value){h<<"<div class=\"card\"><div class=\"label\">"<<label<<"</div><div class=\"value\">"<<value<<"</div></div>";};
    card("Files discovered",t.files.size());card("Failed files",t.failed);card("Processed data",std::to_string(t.bytes)+" bytes");card("Duration",std::to_string(t.seconds)+" s");card("Throughput",std::to_string(throughput)+" MiB/s");card("Workers",o.sequential?std::string("sequential"):std::to_string(o.threads));card("Duplicate groups",dups.size());card("Recoverable storage",std::to_string(recoverable)+" bytes");
    h<<"</div><section><h2>Content totals</h2><p>Words: "<<t.words<<" · Lines: "<<t.lines<<" · Keyword matches: "<<t.matches<<"</p></section><section><h2>File type distribution</h2><table><tr><th>Extension</th><th>Files</th></tr>";
    for(const auto&[extension,count]:types) h<<"<tr><td>"<<escape_html(extension)<<"</td><td>"<<count<<"</td></tr>";
    h<<"</table></section><section><h2>Largest files</h2><ol>";
    std::vector<std::size_t> indices(t.files.size());std::iota(indices.begin(),indices.end(),0);std::sort(indices.begin(),indices.end(),[&](auto a,auto b){return t.files[a].size>t.files[b].size;});
    for(std::size_t i=0;i<std::min<std::size_t>(10,indices.size());++i){const auto& r=t.files[indices[i]];h<<"<li>"<<escape_html(r.path.string())<<" — "<<r.size<<" bytes</li>";}
    h<<"</ol></section><section><h2>Exact duplicates</h2>";
    if(dups.empty()) h<<"<p>No exact duplicate groups found.</p>";
    for(const auto& group:dups){h<<"<ul>";for(auto index:group)h<<"<li>"<<escape_html(t.files[index].path.string())<<"</li>";h<<"</ul>";}
    h<<"</section>";
    for(const auto* graph:{"execution-time.svg","speedup.svg","efficiency.svg"}) {
        std::ifstream graph_file(fs::path("docs")/"graphs"/graph);
        if(graph_file) { const std::string svg((std::istreambuf_iterator<char>(graph_file)),std::istreambuf_iterator<char>()); h<<"<section>"<<svg<<"</section>"; }
    }
    h<<"</body></html>";
    if(!h) throw std::runtime_error("write failed for HTML report: "+o.report.string());
}
static void export_results(const Options&o,const Totals&t){if(o.export_path.empty())return;std::ofstream f(o.export_path);if(!f)throw std::runtime_error("cannot write export: "+o.export_path.string());if(o.export_path.extension()==".json"){f<<"{\"files\":[";for(std::size_t i=0;i<t.files.size();++i){auto&r=t.files[i];if(i)f<<',';f<<"{\"path\":"<<escape_json(r.path.string())<<",\"size\":"<<r.size<<",\"words\":"<<r.words<<",\"lines\":"<<r.lines<<",\"matches\":"<<r.matches<<",\"error\":"<<escape_json(r.error)<<'}';}f<<"],\"total_bytes\":"<<t.bytes<<",\"failed\":"<<t.failed<<'}';}else{f<<"path,size,words,lines,matches,error\n";for(auto&r:t.files)f<<escape_csv(r.path.string())<<','<<r.size<<','<<r.words<<','<<r.lines<<','<<r.matches<<','<<escape_csv(r.error)<<'\n';}}
static void benchmark(const Options& options) {
    struct Row {
        std::string name;
        std::size_t workers;
        std::vector<double> times, waits, utilizations;
        bool equivalent{true};
        Row(std::string label, std::size_t count) : name(std::move(label)), workers(count) {}
    };
    struct RawRun {
        std::string mode, kind;
        int repetition;
        double seconds, wait_ms, utilization;
        std::size_t workers;
        bool equivalent;
    };

    std::vector<Row> rows;
    rows.emplace_back("sequential", 1);
    rows.emplace_back("workers-1", 1);
    rows.emplace_back("workers-2", 2);
    rows.emplace_back("workers-4", 4);
    rows.emplace_back("workers-8", 8);
    rows.emplace_back("workers-16", 16);
    std::vector<std::size_t> order(rows.size());
    std::iota(order.begin(), order.end(), 0);
    std::mt19937 random(20261220);
    const fs::path summary_path = options.export_path.empty() ? "benchmark_results.csv" : options.export_path;
    Options scan = options;
    scan.benchmark = false;
    scan.export_path.clear();
    const Totals expected = process(scan, 1, true);
    std::vector<RawRun> raw;

    // Warm each configuration once, then shuffle configurations independently
    // for each measured round to reduce ordering and thermal bias.
    std::shuffle(order.begin(), order.end(), random);
    for (const auto index : order) {
        auto& row = rows[index];
        const bool sequential = index == 0;
        const Totals warm = process(scan, row.workers, sequential);
        raw.push_back({row.name, "warmup", 0, warm.seconds, warm.wait_ms, warm.utilization,
                       sequential ? 1 : row.workers, same_totals(expected, warm)});
    }
    for (int repetition = 1; repetition <= 5; ++repetition) {
        std::shuffle(order.begin(), order.end(), random);
        for (const auto index : order) {
            auto& row = rows[index];
            const bool sequential = index == 0;
            const Totals result = process(scan, row.workers, sequential);
            const bool equivalent = same_totals(expected, result);
            row.equivalent = row.equivalent && equivalent;
            row.times.push_back(result.seconds);
            row.waits.push_back(result.wait_ms);
            row.utilizations.push_back(result.utilization);
            raw.push_back({row.name, "measured", repetition, result.seconds, result.wait_ms,
                           result.utilization, sequential ? 1 : row.workers, equivalent});
        }
    }
    for (auto& row : rows) {
        std::sort(row.times.begin(), row.times.end());
        std::sort(row.waits.begin(), row.waits.end());
        std::sort(row.utilizations.begin(), row.utilizations.end());
    }

    const double sequential_median = rows.front().times[2];
    std::ofstream summary(summary_path);
    if (!summary) throw std::runtime_error("cannot open benchmark CSV: " + summary_path.string());
    summary << "mode,median_seconds,min_seconds,max_seconds,throughput_mib_s,speedup,parallel_efficiency,avg_wait_ms,worker_utilization_pct,actual_workers,output_equivalent\n";
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        const double median = row.times[2];
        const double throughput = median > 0 ? static_cast<double>(expected.bytes) / 1048576.0 / median : 0;
        const double speedup = median > 0 ? sequential_median / median : 0;
        const double efficiency = i == 0 ? 1 : speedup / static_cast<double>(row.workers);
        summary << row.name << ',' << median << ',' << row.times.front() << ',' << row.times.back()
                << ',' << throughput << ',' << speedup << ',' << efficiency << ',' << row.waits[2]
                << ',' << row.utilizations[2] << ',' << row.workers << ','
                << (row.equivalent ? "true" : "false") << '\n';
        std::cout << row.name << " median=" << median << " s throughput=" << throughput
                  << " MiB/s speedup=" << speedup << " efficiency=" << efficiency
                  << " avg_wait_ms=" << row.waits[2] << " utilization=" << row.utilizations[2]
                  << "% equivalent=" << row.equivalent << '\n';
    }

    const fs::path raw_path = summary_path.parent_path() / (summary_path.stem().string() + "_raw.csv");
    std::ofstream raw_csv(raw_path);
    if (!raw_csv) throw std::runtime_error("cannot create raw benchmark CSV: " + raw_path.string());
    raw_csv << "mode,run_type,repetition,elapsed_seconds,average_wait_ms,worker_utilization_pct,actual_workers,output_equivalent\n";
    for (const auto& run : raw)
        raw_csv << run.mode << ',' << run.kind << ',' << run.repetition << ',' << run.seconds << ','
                << run.wait_ms << ',' << run.utilization << ',' << run.workers << ','
                << (run.equivalent ? "true" : "false") << '\n';
    std::cout << "Raw runs: " << raw_path << '\n';
}
static Options parse(int argc,char**argv){Options o;for(int i=1;i<argc;++i){std::string a=argv[i];auto val=[&](){if(i+1>=argc)throw std::runtime_error("missing value for "+a);return std::string(argv[++i]);};if(a=="--help"){std::cout<<"--input DIR [--threads N] [--policy fcfs|priority|smallest|ml-sjf] [--model FILE] [--sequential] [--duplicates] [--keyword TEXT] [--extensions .txt,.bin] [--report PATH] [--export PATH.csv|PATH.json] [--benchmark]\n";std::exit(0);}else if(a=="--input")o.input=val();else if(a=="--threads")o.threads=std::stoul(val());else if(a=="--policy")o.policy=val();else if(a=="--model")o.model=val();else if(a=="--keyword")o.keyword=val();else if(a=="--report")o.report=val();else if(a=="--export")o.export_path=val();else if(a=="--extensions"){std::stringstream ss(val());std::string e;while(std::getline(ss,e,','))o.extensions.insert(lower(e));}else if(a=="--sequential")o.sequential=true;else if(a=="--duplicates")o.duplicates=true;else if(a=="--benchmark")o.benchmark=true;else throw std::runtime_error("unknown option: "+a);}return o;}
int main(int argc,char**argv){try{Options o=parse(argc,argv);std::error_code ec;if(o.input.empty()||!fs::is_directory(o.input,ec))throw std::runtime_error("provide a valid --input directory");if(o.threads==0||o.threads>256)throw std::runtime_error("--threads must be between 1 and 256");if(o.policy!="priority"&&o.policy!="fcfs"&&o.policy!="smallest"&&o.policy!="ml-sjf")throw std::runtime_error("policy must be fcfs, priority, smallest, or ml-sjf");if(o.benchmark){benchmark(o);return 0;}auto t=process(o,o.threads,o.sequential);auto d=o.duplicates?find_duplicates(t.files):std::vector<std::vector<std::size_t>>{};write_report(o,t,d);export_results(o,t);std::cout<<"files="<<t.files.size()<<" failed="<<t.failed<<" bytes="<<t.bytes<<" words="<<t.words<<" lines="<<t.lines<<" keyword_matches="<<t.matches<<" duplicate_groups="<<d.size()<<" seconds="<<t.seconds<<"\n";return t.failed?1:0;}catch(const std::exception&e){std::cerr<<"file_processor: "<<e.what()<<'\n';return 2;}}
