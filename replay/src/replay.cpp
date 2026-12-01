#include "rcaviar/replay.hpp"
#include "garcht/garch.hpp"
#include "garcht/math.hpp"
#include "ewmar/ewma.hpp"
#include "ewmar/seasonality.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>

namespace rcaviar {
namespace {
using Clock=std::chrono::steady_clock;
// Names follow the definitions used across the repository: "EWMA-N (ref)" is RiskMetrics
// (lambda 0.94 fixed, raw returns); "EWMA-N" has its lambda estimated and/or the U profile.
std::string model_name(const ReplayConfig& cfg,bool diurnal,std::size_t m) {
    if (m==0) return "Realized-CAViaR";
    if (m==1) return !diurnal && !cfg.estimate_lambda && cfg.ewma_lambda==.94 ? "EWMA-N (ref)" : "EWMA-N";
    if (m==3) return "EWMA-t";
    return "GARCH-t";
}
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double,std::nano>(Clock::now()-start).count();
}
std::size_t session_at(const ReplayInput& in,std::int64_t time) {
    return static_cast<std::size_t>(std::upper_bound(in.session_starts.begin(),in.session_starts.end(),time)-in.session_starts.begin()-1);
}
std::size_t phase_at(const ReplayInput& in,std::int64_t time) {
    if (in.shared) return 0;
    const auto anchor=std::upper_bound(in.phase_starts.begin(),in.phase_starts.end(),time)-1;
    return static_cast<std::size_t>((time-*anchor)/60%5);
}
struct BaselineState {
    ewmar::EwmaCovariance ewma{1};
    double lambda=.94;
    garcht::GarchFilter garch;
    double student_tail=0;
    double ewma_nu=8, ewma_t_tail=0;  // EWMA-t: unit-variance t quantile on the EWMA sigma
};
// Lambda by Gaussian predictive quasi-likelihood (as in the ewma module): the first quarter of
// the history sets the starting variance and is not scored.
double estimate_ewma_lambda(const std::vector<double>& y,double fallback) {
    const std::size_t n=y.size(), burn=std::min(n/2,std::max<std::size_t>(n/4,11));
    double squares=0; std::size_t k=0;
    for (std::size_t i=0;i<burn;++i) if (std::isfinite(y[i])) { squares+=y[i]*y[i]; ++k; }
    if (k<10 || !(squares>0)) return fallback;
    return ewmar::estimate_lambda(y,1,burn,n,{squares/static_cast<double>(k)},.80,.999);
}
// One-step-ahead standardized EWMA residuals of a history (first quarter = burn-in, not
// scored), for the nu of EWMA-t: the same predictive variances the lambda estimate scores.
std::vector<double> ewma_residuals(const std::vector<double>& y,double lambda) {
    const std::size_t n=y.size(), burn=std::min(n/2,std::max<std::size_t>(n/4,11));
    double v=0; std::size_t k=0;
    for (std::size_t i=0;i<burn;++i) if (std::isfinite(y[i])) { v+=y[i]*y[i]; ++k; }
    std::vector<double> u;
    if (k<10 || !(v>0)) return u;
    v/=static_cast<double>(k);
    for (std::size_t i=burn;i<n;++i) {
        if (!std::isfinite(y[i])) continue;
        u.push_back(y[i]/std::sqrt(v));
        v=lambda*v+(1-lambda)*y[i]*y[i];
    }
    return u;
}
struct BenchStats { double mean=0,p50=0,p95=0,p99=0; std::size_t updates=0; };
// Times `step` (one forecast's model work) in batches, so the clock resolution and overhead
// (100 ns on Windows) are spread over `batch` updates. Percentiles are over batch means.
template<class Step> BenchStats time_batches(std::size_t ops,std::size_t batch,std::size_t min_updates,Step&& step) {
    BenchStats stats;
    if (ops==0 || batch==0) return stats;
    volatile double sink=0;
    for (std::size_t i=0;i<ops;++i) sink=sink+step(i);  // warm-up pass
    std::vector<double> per_update;
    double total_ns=0;
    std::size_t k=0;
    while (stats.updates<min_updates || per_update.size()<5) {
        const auto start=Clock::now();
        double acc=0;
        for (std::size_t j=0;j<batch;++j) { acc+=step(k); if (++k==ops) k=0; }
        const double ns=elapsed(start);
        sink=sink+acc;
        per_update.push_back(ns/static_cast<double>(batch));
        total_ns+=ns; stats.updates+=batch;
    }
    std::sort(per_update.begin(),per_update.end());
    auto pct=[&](double q){return per_update[static_cast<std::size_t>(q*static_cast<double>(per_update.size()-1))];};
    stats.mean=total_ns/static_cast<double>(stats.updates);
    stats.p50=pct(.5); stats.p95=pct(.95); stats.p99=pct(.99);
    return stats;
}
void validate(const ReplayInput& in,const ReplayConfig& cfg) {
    if (in.windows.empty() || in.session_starts.empty() || in.training_sessions==0 || in.horizon_seconds<=0)
        throw std::invalid_argument("replay needs windows, sessions and a positive horizon/training window");
    if (!std::isfinite(cfg.exposure) || !std::isfinite(cfg.confidence) || cfg.confidence<=.5 || cfg.confidence>=1
        || !std::isfinite(cfg.ewma_lambda) || cfg.ewma_lambda<=0 || cfg.ewma_lambda>=1)
        throw std::invalid_argument("invalid exposure, confidence or EWMA lambda");
    if (cfg.compare && in.horizon_seconds!=(in.shared?900:300))
        throw std::invalid_argument("unsupported comparison horizon");
    if (!std::is_sorted(in.session_starts.begin(),in.session_starts.end())
        || std::adjacent_find(in.session_starts.begin(),in.session_starts.end())!=in.session_starts.end()
        || in.session_starts.front()>in.windows.front().forecast_time)
        throw std::invalid_argument("invalid session boundaries");
    if (cfg.compare && !in.shared && (in.phase_starts.empty() || in.phase_starts.front()>in.windows.front().forecast_time
        || !std::is_sorted(in.phase_starts.begin(),in.phase_starts.end())
        || std::adjacent_find(in.phase_starts.begin(),in.phase_starts.end())!=in.phase_starts.end()))
        throw std::invalid_argument("invalid high-frequency phase anchors");
    std::int64_t last=-1;
    for (const auto& w:in.windows) {
        if (w.forecast_time<=last || w.target_time-w.forecast_time!=in.horizon_seconds
            || std::isinf(w.observation.aggregate_return) || std::isinf(w.observation.realized_variance)
            || (std::isfinite(w.observation.aggregate_return)!=std::isfinite(w.observation.realized_variance))
            || (w.target_slot<0 && !std::isfinite(w.observation.aggregate_return))
            || w.observation.realized_variance<0 || std::isinf(w.observation.target_return))
            throw std::invalid_argument("invalid replay window");
        last=w.forecast_time;
    }
    if (!in.return_slots.empty() && (in.return_slots.size()!=in.returns.size() || in.bars_per_day<=0))
        throw std::invalid_argument("return slots are inconsistent with the return grid");
    if (!in.return_confirmations.empty() && in.return_confirmations.size()!=in.returns.size())
        throw std::invalid_argument("return confirmation grid is inconsistent");
    if (in.return_times.size()!=in.returns.size() || (cfg.compare && in.returns.empty())
        || (!in.return_times.empty() && in.return_times.front()<in.session_starts.front())
        || (cfg.compare && !in.shared && in.return_times.front()<in.phase_starts.front()))
        throw std::invalid_argument("return grid is absent or inconsistent");
    last=-1;
    for (std::size_t i=0;i<in.return_times.size();++i) {
        if (in.return_times[i]<=last || std::isinf(in.returns[i])) throw std::invalid_argument("invalid return grid");
        last=in.return_times[i];
    }
}
}
ReplayInput shared_input(const SharedData& data) {
    ReplayInput in;
    in.windows=data.windows; in.return_times=data.return_times; in.returns=data.returns;
    in.return_confirmations=data.return_confirmations;
    in.return_slots=data.return_slots; in.bars_per_day=data.bars_per_day;
    in.session_starts=data.session_starts; in.cutoff=data.cutoff; in.horizon_seconds=900;
    in.training_sessions=data.training_sessions; in.shared=true;
    in.description=std::string(data.return_confirmations.empty() ? "Shared 15m bars; preceding 1h features" :
        "Shared 15m bars; last four completed trading bars")+ "; no overnight targets. Sessions="+std::to_string(data.sessions)
        +"; initial training sessions="+std::to_string(data.training_sessions)+"; bad rows="+std::to_string(data.bad_rows)
        +"; duplicates="+std::to_string(data.duplicates)+"; "+data.protection;
    return in;
}
double position_var(double exposure,double q) {
    if (!std::isfinite(exposure) || !std::isfinite(q) || q>0) throw std::invalid_argument("invalid signed position quantile");
    const double value=exposure<0 ? -exposure*std::expm1(-q) : -exposure*std::expm1(q);
    if (!std::isfinite(value)) throw std::overflow_error("monetary VaR overflow");
    return value;
}
ReplayResult run_replay(const ReplayInput& in,const ReplayConfig& cfg) {
    validate(in,cfg);
    const auto first=std::lower_bound(in.windows.begin(),in.windows.end(),in.cutoff,
        [](const Window& w,std::int64_t t){return w.forecast_time<t;});
    if (first==in.windows.end()) throw std::invalid_argument("no out-of-sample forecasts");
    ReplayResult result;
    const double sign=cfg.exposure<0?-1.0:1.0, tau=1-cfg.confidence;
    const std::size_t models=cfg.compare?4:1;
    std::optional<Filter> caviar;
    const std::size_t phases=in.shared?1:5;
    std::vector<BaselineState> baselines(phases);
    const double normal_tail=garcht::math::norm_ppf(tau);
    std::size_t previous_session=std::numeric_limits<std::size_t>::max(), return_cursor=0;
    std::int64_t next_evaluation=-1;
    // Diurnal profile of the baselines (shared mode): r / s_slot enters the filters, and the
    // forecast for a target bar is scaled back by that bar's factor.
    const bool use_diurnal=cfg.compare && cfg.diurnal && in.shared && !in.return_slots.empty() && in.bars_per_day>0;
    result.diurnal=use_diurnal;
    std::vector<double> profile;
    auto factor_at=[&](std::size_t j) {
        if (profile.empty()) return 1.0;
        const int slot=in.return_slots[j];
        return slot>=0 && static_cast<std::size_t>(slot)<profile.size() ? profile[static_cast<std::size_t>(slot)] : 1.0;
    };
    auto target_factor=[&](std::int64_t forecast_time,int target_slot) {
        if (profile.empty()) return 1.0;
        if (target_slot>=0) return profile.at(static_cast<std::size_t>(target_slot));
        const auto it=std::lower_bound(in.return_times.begin(),in.return_times.end(),forecast_time);
        if (it==in.return_times.end() || *it!=forecast_time) return 1.0;
        const int slot=in.return_slots[static_cast<std::size_t>(it-in.return_times.begin())]+1;
        return slot>=1 && static_cast<std::size_t>(slot)<profile.size() ? profile[static_cast<std::size_t>(slot)] : 1.0;
    };
    // Per forecast: the returns its baseline update consumed, for the latency benchmark.
    std::vector<std::pair<std::size_t,std::size_t>> consumed;
    std::optional<std::pair<std::size_t,BaselineState>> pending_return;
    const auto confirmation_at=[&](std::size_t j) {
        return in.return_confirmations.empty() ? std::int64_t{0} : in.return_confirmations[j];
    };
    auto advance_baselines=[&](std::int64_t through) {
        // Before confirmation, propagate a missing return. On confirmation, restore the
        // state before that observation and replay through the current bar.
        if (pending_return && confirmation_at(pending_return->first)<=through) {
            return_cursor=pending_return->first;
            baselines.front()=pending_return->second;
            pending_return.reset();
        }
        const auto begin=return_cursor;
        while (return_cursor<in.returns.size() && in.return_times[return_cursor]<=through) {
            const auto j=return_cursor++;
            auto& state=baselines[phase_at(in,in.return_times[j])];
            const bool pending=confirmation_at(j)>through;
            if (pending) pending_return.emplace(j,state);
            double r=pending ? std::nan("") : sign*in.returns[j]/factor_at(j);
            state.ewma.update(&r,state.lambda);
            state.garch.update(r);
        }
        return std::pair{begin,return_cursor};
    };
    auto calibrate=[&](std::size_t session,std::int64_t effective,std::int64_t end) {
        Calibration record;
        record.effective_time=effective; record.training_end=end;
        const std::size_t start_session=session>in.training_sessions?session-in.training_sessions:0;
        record.training_start=in.session_starts[start_session];
        std::vector<Observation> training;
        for (const auto& w:in.windows) {
            if (w.forecast_time>=effective) break;
            if (w.forecast_time<record.training_start || w.confirmed_at>end
                || !std::isfinite(w.observation.aggregate_return)) continue;
            auto row=w.observation;
            row.target_return=w.target_time<=end?sign*row.target_return:std::nan("");
            training.push_back(row);
        }
        auto start=Clock::now();
        try {
            auto options=cfg.fit_options; options.tau=tau;
            if (caviar && !result.calibrations.empty()) options.warm_start=result.calibrations.back().caviar.params;
            record.caviar=fit(training,options);
            caviar.emplace(record.caviar.params,record.caviar.last_quantile);
            record.status[0]=record.caviar.converged?"fitted":"not_converged";
        } catch (const std::exception&) {
            if (!caviar) throw;
            record.caviar=result.calibrations.back().caviar;
            record.caviar.last_quantile=caviar->quantile();
            record.status[0]="previous_fit";
        }
        record.elapsed_ms[0]=elapsed(start)/1e6;
        if (cfg.compare) {
            const auto begin=std::lower_bound(in.return_times.begin(),in.return_times.end(),record.training_start);
            const auto stop=std::upper_bound(in.return_times.begin(),in.return_times.end(),end);
            if (use_diurnal) {  // U profile of the training window, as in the ewma/garch_t engines
                std::vector<double> rows; std::vector<int> slots;
                for (auto it=begin;it!=stop;++it) {
                    const auto j=static_cast<std::size_t>(it-in.return_times.begin());
                    if (in.return_slots[j]>=0) { rows.push_back(in.returns[j]); slots.push_back(in.return_slots[j]); }
                }
                ewmar::DiurnalProfile estimated(in.bars_per_day,1,ewmar::DiurnalMode::Pooled);
                estimated.estimate(rows,slots);
                profile=estimated.pooled();
                record.diurnal=profile;
            }
            std::vector<std::vector<double>> histories(phases);
            for (auto it=begin;it!=stop;++it) {
                const auto j=static_cast<std::size_t>(it-in.return_times.begin());
                histories[phase_at(in,*it)].push_back(sign*in.returns[j]/factor_at(j));
            }
            for (std::size_t phase=0;phase<phases;++phase) {
                auto& state=baselines[phase];
                const auto& history=histories[phase];
                BaselineCalibration b; b.phase=phase;
                start=Clock::now();
                const auto observed=std::count_if(history.begin(),history.end(),[](double r){return std::isfinite(r);});
                if (observed<100) {
                    if (result.calibrations.empty()) throw std::invalid_argument("baseline phase needs at least 100 observed training returns; use --caviar-only for short histories");
                    b.status[0]="previous_fit";
                } else {
                    state.lambda=cfg.estimate_lambda?estimate_ewma_lambda(history,cfg.ewma_lambda):cfg.ewma_lambda;
                    state.ewma.set(ewmar::initial_covariance(history,1,0,history.size()));
                    for (double r:history) state.ewma.update(&r,state.lambda);
                    b.status[0]="fitted";
                }
                b.ewma_variance=state.ewma(0,0);
                b.ewma_lambda=state.lambda;
                b.elapsed_ms[0]=elapsed(start)/1e6;
                // EWMA-t: nu by maximum likelihood of a unit-variance t (as in the ewma module) on the
                // window's standardized EWMA residuals; the sigma is EWMA-N's.
                start=Clock::now();
                const auto residuals=ewma_residuals(history,state.lambda);
                if (residuals.size()<100) {
                    if (result.calibrations.empty()) throw std::invalid_argument("EWMA-t needs at least 100 standardized training residuals");
                    b.status[2]="previous_fit";
                } else {
                    state.ewma_nu=garcht::fit_student_shock(residuals,2.5,60).nu;
                    b.status[2]="fitted";
                }
                state.ewma_t_tail=garcht::math::std_t_ppf(tau,state.ewma_nu);
                b.ewma_nu=state.ewma_nu;
                b.elapsed_ms[2]=elapsed(start)/1e6;
                start=Clock::now();
                garcht::FitOptions options; options.compute_std_errors=false;
                const auto fitted=garcht::fit_garch(history,garcht::GarchSpec{},options);
                if (!fitted.usable()) {
                    if (result.calibrations.empty()) throw std::runtime_error("initial GARCH fit failed (phase "+std::to_string(phase)
                        +"): "+fitted.message+"; use --caviar-only for short histories");
                    b.status[1]="previous_fit";
                } else {
                    state.garch.reset(fitted.params,fitted.next_variance);
                    state.student_tail=garcht::math::std_t_ppf(tau,fitted.params.nu);
                    b.status[1]=garcht::to_string(fitted.status);
                }
                const auto& p=state.garch.params();
                b.garch_params={p.mu,p.omega,p.alpha,p.beta,p.nu};
                b.elapsed_ms[1]=elapsed(start)/1e6;
                record.elapsed_ms[1]+=b.elapsed_ms[0]; record.elapsed_ms[2]+=b.elapsed_ms[1];
                record.elapsed_ms[3]+=b.elapsed_ms[0]+b.elapsed_ms[2];
                record.baselines.push_back(b);
            }
            return_cursor=static_cast<std::size_t>(stop-in.return_times.begin());
        }
        result.calibrations.push_back(record);
    };
    std::vector<const Window*> catch_up;
    for (const auto& w:in.windows)
        if (w.confirmed_at>0 && std::isfinite(w.observation.aggregate_return)) catch_up.push_back(&w);
    std::size_t next_catch_up=0;
    std::vector<const Window*> caviar_updates;
    for (auto it=first;it!=in.windows.end();++it) {
        const auto& w=*it;
        const auto session=session_at(in,w.forecast_time);
        if (!caviar || (cfg.refit==RefitSchedule::Daily && session!=previous_session)) {
            const auto end=caviar?in.session_starts[session]-1:in.cutoff;
            if (caviar && cfg.compare) advance_baselines(end);
            calibrate(session,w.forecast_time,end);
        }
        previous_session=session;
        while (next_catch_up<catch_up.size() && catch_up[next_catch_up]->confirmed_at<=w.forecast_time) {
            const auto& delayed=*catch_up[next_catch_up++];
            if (delayed.confirmed_at<=result.calibrations.back().training_end) continue;
            caviar->update(delayed.observation.aggregate_return,delayed.observation.realized_variance);
            caviar_updates.push_back(&delayed);
        }
        if (!w.emit && w.target_slot<0) {  // session-only reference replay
            caviar->update(w.observation.aggregate_return,w.observation.realized_variance);
            continue;
        }
        Forecast f;
        f.forecast_time=w.forecast_time; f.target_time=w.target_time; f.target_slot=w.target_slot;
        f.aggregate_return=w.observation.aggregate_return; f.realized_variance=w.observation.realized_variance;
        f.target_return=w.scored_return?*w.scored_return:w.observation.target_return;
        f.held_price=w.held_price;
        f.caviar_issued=w.emit && std::isfinite(f.aggregate_return);
        if (f.caviar_issued) {
            f.quantile[0]=caviar->update(f.aggregate_return,f.realized_variance);
            f.var[0]=position_var(cfg.exposure,f.quantile[0]);
            caviar_updates.push_back(&w);
        } else {
            f.aggregate_return=f.realized_variance=f.quantile[0]=f.var[0]=std::nan("");
        }
        if (cfg.compare) {
            auto& selected=baselines[phase_at(in,w.forecast_time)];
            consumed.push_back(advance_baselines(w.forecast_time));
            const double s=target_factor(w.forecast_time,w.target_slot);
            f.quantile[1]=normal_tail*std::sqrt(selected.ewma(0,0))*s; f.var[1]=position_var(cfg.exposure,f.quantile[1]);
            f.quantile[2]=(selected.garch.mean()+selected.student_tail*std::sqrt(selected.garch.variance()))*s;
            f.var[2]=position_var(cfg.exposure,f.quantile[2]);
            f.quantile[3]=selected.ewma_t_tail*std::sqrt(selected.ewma(0,0))*s; f.var[3]=position_var(cfg.exposure,f.quantile[3]);
        }
        // In shared mode each target is scheduled once. In the staggered replay,
        // select non-overlapping targets regardless of outcome availability.
        if (f.forecast_time>=next_evaluation) {
            next_evaluation=f.target_time;
            f.evaluated=f.caviar_issued && std::isfinite(f.target_return);
        }
        result.forecasts.push_back(f);
    }
    // ---- model-stage latency, timed in batches over the out-of-sample sequence. Each step is
    // one forecast's model work: CAViaR recursion; baseline updates with the returns that
    // forecast consumed (deseasonalized) + quantile; then monetary VaR. Values are prepared
    // beforehand, so lookups and CSV are excluded; states are copies of the final ones.
    std::vector<BenchStats> bench(models);
    {
        const std::size_t ops=result.forecasts.size();
        Filter filter=*caviar;
        bench[0]=time_batches(caviar_updates.size(),cfg.benchmark_batch,cfg.benchmark_min_updates,[&](std::size_t i) {
            const auto& row=caviar_updates[i]->observation;
            return position_var(cfg.exposure,filter.update(row.aggregate_return,row.realized_variance));
        });
        if (cfg.compare) {
            std::vector<double> y(in.returns.size());
            std::vector<std::size_t> phase_of(in.returns.size());
            for (std::size_t j=0;j<y.size();++j) { y[j]=sign*in.returns[j]; phase_of[j]=phase_at(in,in.return_times[j]); }
            std::vector<double> divisor(in.returns.size()), scale(ops);
            for (std::size_t j=0;j<y.size();++j) divisor[j]=factor_at(j);
            std::vector<std::size_t> selected(ops);
            for (std::size_t i=0;i<ops;++i) {
                scale[i]=target_factor(result.forecasts[i].forecast_time,result.forecasts[i].target_slot);
                selected[i]=phase_at(in,result.forecasts[i].forecast_time);
            }
            const auto observed_at=[&](std::size_t j,std::size_t forecast) {
                return confirmation_at(j)>result.forecasts[forecast].forecast_time
                    ? std::nan("") : y[j]/divisor[j];
            };
            auto states=baselines;
            bench[1]=time_batches(ops,cfg.benchmark_batch,cfg.benchmark_min_updates,[&](std::size_t i) {
                for (std::size_t j=consumed[i].first;j<consumed[i].second;++j) {
                    auto& state=states[phase_of[j]];
                    double r=observed_at(j,i); state.ewma.update(&r,state.lambda);
                }
                return position_var(cfg.exposure,normal_tail*std::sqrt(states[selected[i]].ewma(0,0))*scale[i]);
            });
            states=baselines;
            bench[2]=time_batches(ops,cfg.benchmark_batch,cfg.benchmark_min_updates,[&](std::size_t i) {
                for (std::size_t j=consumed[i].first;j<consumed[i].second;++j) states[phase_of[j]].garch.update(observed_at(j,i));
                const auto& g=states[selected[i]];
                return position_var(cfg.exposure,(g.garch.mean()+g.student_tail*std::sqrt(g.garch.variance()))*scale[i]);
            });
            states=baselines;
            bench[3]=time_batches(ops,cfg.benchmark_batch,cfg.benchmark_min_updates,[&](std::size_t i) {
                for (std::size_t j=consumed[i].first;j<consumed[i].second;++j) {
                    auto& state=states[phase_of[j]];
                    double r=observed_at(j,i); state.ewma.update(&r,state.lambda);
                }
                const auto& e=states[selected[i]];
                return position_var(cfg.exposure,e.ewma_t_tail*std::sqrt(e.ewma(0,0))*scale[i]);
            });
        }
    }
    for (std::size_t m=0;m<models;++m) {
        ModelSummary summary; summary.model=model_name(cfg,use_diurnal,m);
        std::vector<int> hits; std::vector<bool> adjacent;
        std::map<int,std::vector<int>> hour_hits;
        std::int64_t previous_target=-1;
        for (const auto& f:result.forecasts) {
            if (!f.evaluated) continue;
            const int hit=sign*f.target_return<f.quantile[m];
            hits.push_back(hit);
            hour_hits[static_cast<int>(((f.forecast_time%86400)+86400)%86400/3600)].push_back(hit);
            adjacent.push_back(f.forecast_time==previous_target);
            previous_target=f.target_time;
            summary.mean_pinball+=pinball(sign*f.target_return,f.quantile[m],tau);
        }
        if (hits.empty()) throw std::invalid_argument("no observed out-of-sample targets");
        summary.coverage=coverage_with_boundaries(hits,adjacent,tau);
        for (const auto& [hour,group]:hour_hits) summary.by_hour.push_back({hour,garcht::coverage_test(group,tau)});
        summary.mean_pinball/=static_cast<double>(hits.size());
        summary.mean_ns=bench[m].mean; summary.p50_ns=bench[m].p50; summary.p95_ns=bench[m].p95; summary.p99_ns=bench[m].p99;
        summary.benchmark_updates=bench[m].updates;
        summary.updates_per_second=summary.mean_ns>0?1e9/summary.mean_ns:std::numeric_limits<double>::infinity();
        // Persistent numeric state: CAViaR 4 coefficients + quantile; EWMA variance + lambda per
        // phase (EWMA-t: + its tail factor); GARCH filter + tail factor per phase; the U profile
        // is shared by the baselines.
        const std::size_t profile_bytes=profile.size()*sizeof(double);
        summary.state_bytes=m==0?sizeof(Filter):m==1?phases*2*sizeof(double)+profile_bytes
            :m==3?phases*3*sizeof(double)+profile_bytes
            :phases*(sizeof(garcht::GarchFilter)+sizeof(double))+profile_bytes;
        result.summaries.push_back(summary);
    }
    return result;
}
void write_results(const ReplayInput& in,const ReplayConfig& cfg,const ReplayResult& result,const std::string& folder) {
    std::filesystem::create_directories(folder);
    auto output=[&](const char* name){
        std::ofstream file(std::filesystem::path(folder)/name);
        if (!file) throw std::runtime_error(std::string("cannot write ")+name);
        file << std::setprecision(17); return file;
    };
    auto forecasts=output("forecasts.csv"), risk=output(in.shared?"risk_15m.csv":"risk_5m.csv"), backtest=output("backtest_summary.csv"),
        parameters=output("params_daily.csv"), benchmark=output("benchmark.csv"), report=output("report.txt"),
        by_hour=output("backtest_by_hour.csv");
    auto availability=output("availability.csv");
    availability << "model,forecast_time,target_time,target_slot,status,outcome_observed\n";
    auto name=[&](std::size_t m){return result.summaries[m].model;};
    forecasts << "model,forecast_time,target_time,aggregate_return,realized_variance,quantile,exposure,var,target_return,realized_pnl,exception,evaluated\n";
    risk << "model,forecast_time,target_time,exposure,confidence,var,realized_pnl,evaluated\n";
    for (const auto& f:result.forecasts) for (std::size_t m=0;m<result.summaries.size();++m) {
        const bool observed=std::isfinite(f.target_return);
        const bool issued=m!=0 || f.caviar_issued;
        const char* status=issued ? "issued" : f.held_price ? "held_price" : "missing_features";
        availability << name(m) << ',' << f.forecast_time << ',' << f.target_time << ',' << f.target_slot
            << ',' << status << ',' << observed << '\n';
        if (!issued) continue;
        const double pnl=observed?cfg.exposure*std::expm1(f.target_return):std::nan("");
        // Output quantile uses the original asset-return direction (upper tail for shorts).
        const double q=cfg.exposure<0?-f.quantile[m]:f.quantile[m];
        forecasts << name(m) << ',' << f.forecast_time << ',' << f.target_time << ',' << f.aggregate_return << ',' << f.realized_variance
            << ',' << q << ',' << cfg.exposure << ',' << f.var[m] << ',' << f.target_return << ',' << pnl << ',';
        if (observed) forecasts << ((cfg.exposure<0?-f.target_return:f.target_return)<f.quantile[m]);
        forecasts << ',' << f.evaluated << '\n';
        risk << name(m) << ',' << f.forecast_time << ',' << f.target_time << ',' << cfg.exposure << ',' << cfg.confidence
            << ',' << f.var[m] << ',' << pnl << ',' << f.evaluated << '\n';
    }
    backtest << "model,confidence,n,exceptions,rate,expected_rate,kupiec_p,christoffersen_ind_p,conditional_coverage_p,mean_pinball\n";
    benchmark << "model,mean_ns,p50_ns,p95_ns,p99_ns,updates_per_second,state_bytes,timed_updates,batch_size\n";
    by_hour << "model,hour,n,exceptions,rate,expected_rate,kupiec_p\n";
    std::int64_t first_tod=86400, last_tod=-1;
    for (const auto& f:result.forecasts) if (f.evaluated) {
        const auto tod=((f.forecast_time%86400)+86400)%86400;
        first_tod=std::min(first_tod,tod); last_tod=std::max(last_tod,tod);
    }
    auto clock_text=[](std::int64_t seconds) {
        char text[8]; std::snprintf(text,sizeof text,"%02d:%02d",static_cast<int>(seconds/3600),static_cast<int>(seconds%3600/60));
        return std::string(text);
    };
    report << "Matched intraday VaR replay\n" << in.description << "\nConfidence: " << cfg.confidence << "; signed exposure: " << cfg.exposure
        << "\nRefit: " << (cfg.refit==RefitSchedule::Daily?"daily rolling":"once") << "; calibrations: " << result.calibrations.size()
        << "\nInitial training cutoff: " << in.cutoff << "; horizon seconds: " << in.horizon_seconds
        << "\nOOS forecast times: " << result.forecasts.size()
        << "\nReturns/quantiles are log returns. Monetary VaR and P&L use expm1 (no linear P&L approximation).\n"
        << "Evaluation: same observed non-overlapping targets for every model; independence excludes session/gap transitions.\n"
        << "EWMA: lambda " << (cfg.estimate_lambda?"estimated at each calibration (Gaussian predictive QLIKE)":"fixed at "+std::to_string(cfg.ewma_lambda))
        << "; EWMA-t: the EWMA-N sigma with a unit-variance t tail, nu estimated at each calibration (maximum likelihood on the standardized EWMA residuals)"
        << "; GARCH: zero-mean Student-t; baselines " << (result.diurnal?"deseasonalized by the U profile of each training window (r / s_slot)":"without diurnal adjustment") << ".\n"
        << "Evaluated targets start between " << clock_text(first_tod) << " and " << clock_text(last_tod)
        << " (exchange clock). Per-model issuance is in availability.csv.\n"
        << (in.shared?std::string("Baselines: one filter each, on 15m returns")+(result.diurnal?" divided by the U profile":" (no diurnal adjustment)")+", exact next-bar targets.\n"
            :"Baselines: five staggered filters each, non-overlapping 5m returns per phase, exact next 5m targets; no variance scaling approximation.\n")
        << "Latency: per forecast, model update(s) + return quantile + monetary VaR, timed in batches of " << cfg.benchmark_batch
        << " over the out-of-sample sequence (clock overhead spread over the batch); prepared inputs, no CSV/features/scoring/refit.\n"
        << "Baselines consume all intervening observations of their timeline; CAViaR consumes complete feature windows.\n"
        << "State bytes: persistent filter and cached quantiles only; excludes history, prepared features, allocator overhead and measurements.\n"
        << "Shorts fit the lower tail of -return. Coverage tests are asymptotic; small tail samples have low power.\n";
    for (const auto& s:result.summaries) {
        const auto& c=s.coverage;
        backtest << s.model << ',' << cfg.confidence << ',' << c.n << ',' << c.exceptions << ',' << c.rate << ',' << 1-cfg.confidence
            << ',' << c.p_uc << ',' << c.p_ind << ',' << c.p_cc << ',' << s.mean_pinball << '\n';
        benchmark << s.model << ',' << s.mean_ns << ',' << s.p50_ns << ',' << s.p95_ns << ',' << s.p99_ns << ',' << s.updates_per_second << ',' << s.state_bytes
            << ',' << s.benchmark_updates << ',' << cfg.benchmark_batch << '\n';
        for (const auto& h:s.by_hour)
            by_hour << s.model << ',' << h.hour << ',' << h.coverage.n << ',' << h.coverage.exceptions << ',' << h.coverage.rate
                << ',' << 1-cfg.confidence << ',' << h.coverage.p_uc << '\n';
        report << s.model << ": n=" << c.n << " exceptions=" << c.exceptions << " rate=" << c.rate << " Kupiec_p=" << c.p_uc
            << " independence_p=" << c.p_ind << " conditional_coverage_p=" << c.p_cc << " mean_pinball=" << s.mean_pinball
            << "\n  mean_ns=" << s.mean_ns << " p50_ns=" << s.p50_ns << " p95_ns=" << s.p95_ns << " p99_ns=" << s.p99_ns
            << " updates_per_second=" << s.updates_per_second << " state_bytes=" << s.state_bytes << '\n';
        report << "  exception rate by hour of the target start:";
        for (const auto& h:s.by_hour) report << ' ' << h.hour << "h " << 100*h.coverage.rate << "% (" << h.coverage.exceptions << '/' << h.coverage.n << ')';
        report << '\n';
    }
    parameters << "effective_time,training_start,training_end,model,phase,status,fit_ms,beta0,beta1,beta2,beta3,initial_quantile,last_quantile,mean_pinball,constant_pinball,evaluations,ewma_variance,mu,omega,alpha,beta,nu,lambda\n";
    for (const auto& c:result.calibrations) {
        auto emit=[&](std::size_t model,std::size_t phase,const std::string& status,double ms,const std::array<double,16>& values){
            parameters << c.effective_time << ',' << c.training_start << ',' << c.training_end << ',' << name(model) << ',' << phase << ',' << status << ',' << ms;
            for (double value:values) { parameters << ','; if (std::isfinite(value)) parameters << value; }
            parameters << '\n';
        };
        const auto& p=c.caviar.params;
        std::array<double,16> values; values.fill(std::nan(""));
        values[0]=p.beta0; values[1]=p.beta1; values[2]=p.beta2; values[3]=p.beta3;
        values[4]=c.caviar.initial_quantile; values[5]=c.caviar.last_quantile;
        values[6]=c.caviar.mean_loss; values[7]=c.caviar.constant_loss; values[8]=c.caviar.evaluations;
        emit(0,0,c.status[0],c.elapsed_ms[0],values);
        for (const auto& b:c.baselines) {
            values.fill(std::nan("")); values[9]=b.ewma_variance; values[15]=b.ewma_lambda;
            emit(1,b.phase,b.status[0],b.elapsed_ms[0],values);
            values.fill(std::nan(""));
            std::copy(b.garch_params.begin(),b.garch_params.end(),values.begin()+10);
            emit(2,b.phase,b.status[1],b.elapsed_ms[1],values);
            values.fill(std::nan("")); values[9]=b.ewma_variance; values[14]=b.ewma_nu; values[15]=b.ewma_lambda;
            emit(3,b.phase,b.status[2],b.elapsed_ms[0]+b.elapsed_ms[2],values);
        }
    }
    if (!result.calibrations.empty() && !result.calibrations.back().diurnal.empty()) {
        auto profile_file=output("diurnal_profile.csv");
        profile_file << "slot,factor\n";
        const auto& profile=result.calibrations.back().diurnal;
        for (std::size_t k=0;k<profile.size();++k) profile_file << k << ',' << profile[k] << '\n';
        profile_file.close(); if (!profile_file) throw std::runtime_error("output write failed");
    }
    for (auto* file:{&forecasts,&risk,&backtest,&parameters,&benchmark,&report,&by_hour,&availability}) {
        file->close(); if (!*file) throw std::runtime_error("output write failed");
    }
}
}
