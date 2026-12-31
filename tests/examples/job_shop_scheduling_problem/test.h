#include <fstream>
#include <regex>
#include <sstream>
#include "RolloutController.h"
#include "Results.h"

SCENARIO( "Job shop scheduling problem - rollout invariants", "[examples][job_shop_scheduling_problem]" ) {
  const std::string modelFile = "tests/examples/job_shop_scheduling_problem/Job_shop_scheduling_problem.bpmn";
  const std::string csv =
    "INSTANCE_ID; NODE_ID; INITIALIZATION\n"
    "Machine1; MachineProcess; jobs := 2\n"
    "Machine2; MachineProcess; jobs := 3\n"
    "Machine3; MachineProcess; jobs := 3\n"
    "Order1; OrderProcess; machines := [\"Machine1\",\"Machine2\",\"Machine3\"]\n"
    "Order1; OrderProcess; durations := [3.0,2.0,2.0]\n"
    "Order2; OrderProcess; machines := [\"Machine1\",\"Machine3\",\"Machine2\"]\n"
    "Order2; OrderProcess; durations := [2.0,1.0,4.0]\n"
    "Order3; OrderProcess; machines := [\"Machine2\",\"Machine3\"]\n"
    "Order3; OrderProcess; durations := [4.0,3.0]\n"
  ;

  auto model = std::make_shared<const BPMNOS::Model::Model>(modelFile);

  GIVEN( "Three machines and three orders" ) {
    using Results = BPMNOS::Rollout::Results;

    auto evaluator = std::make_shared<BPMNOS::Execution::GuidedEvaluator>();

    auto greedyResults = std::make_shared<Results>();
    double greedyObj;
    {
      auto provider = std::make_shared<BPMNOS::Execution::StaticDataProvider>(model, csv);
      auto scenario = provider->createScenario(1);
      BPMNOS::Execution::Engine engine(model);
      BPMNOS::Execution::GreedyController controller(evaluator);
      controller.connect(&engine);
      engine.run(std::move(scenario));
      greedyObj = (double)engine.getSystemState()->getObjective();
      greedyResults->add(engine.getSystemState());
    }

    WHEN( "RolloutController runs with all candidates (default config)" ) {
      auto provider = std::make_shared<BPMNOS::Execution::StaticDataProvider>(model, csv);
      auto scenario = provider->createScenario();
      BPMNOS::Execution::Engine engine(model);
      BPMNOS::Execution::Recorder recorder;
      BPMNOS::Rollout::RolloutController<Results> controller(evaluator, greedyResults, { .threads = 1 });
      controller.connect(&engine);
      recorder.subscribe(&engine);
      engine.run(std::move(scenario));
      double rolloutObj = (double)engine.getSystemState()->getObjective();

      THEN( "No process instance fails" ) {
        REQUIRE( recorder.find(nlohmann::json{{"state", "FAILED"}}).size() == 0 );
      }
      AND_THEN( "All six process instances complete" ) {
        REQUIRE( recorder.find({{"state","COMPLETED"}}, nlohmann::json{{"nodeId",nullptr},{"event",nullptr},{"decision",nullptr}}).size() == 3 + 3 );
      }
      AND_THEN( "Rollout objective is at least as good as greedy (invariant 1)" ) {
        REQUIRE( rolloutObj >= greedyObj );
      }
    }

    WHEN( "RolloutController runs with threads=1 and threads=4" ) {
      auto run = [&](unsigned int threads) {
        auto provider = std::make_shared<BPMNOS::Execution::StaticDataProvider>(model, csv);
        auto scenario = provider->createScenario();
        BPMNOS::Execution::Engine engine(model);
        BPMNOS::Rollout::RolloutController<Results> controller(evaluator, greedyResults, { .threads = threads });
        controller.connect(&engine);
        engine.run(std::move(scenario));
        return (double)engine.getSystemState()->getObjective();
      };

      THEN( "Objective is the same regardless of thread count (invariant 3)" ) {
        REQUIRE( run(1) == run(4) );
      }
    }
  }
}

SCENARIO( "Job shop scheduling problem with deferrals - rollout invariants", "[examples][job_shop_scheduling_problem][deferral]" ) {
  std::ifstream file("tests/examples/job_shop_scheduling_problem/Job_shop_scheduling_problem.bpmn");
  std::stringstream buffer;
  buffer << file.rdbuf();
  const std::string source = buffer.str();
  const std::string csv =
    "INSTANCE_ID; NODE_ID; INITIALIZATION\n"
    "Machine1; MachineProcess; jobs := 2\n"
    "Machine2; MachineProcess; jobs := 3\n"
    "Machine3; MachineProcess; jobs := 3\n"
    "Order1; OrderProcess; machines := [\"Machine1\",\"Machine2\",\"Machine3\"]\n"
    "Order1; OrderProcess; durations := [3.0,2.0,2.0]\n"
    "Order2; OrderProcess; machines := [\"Machine1\",\"Machine3\",\"Machine2\"]\n"
    "Order2; OrderProcess; durations := [2.0,1.0,4.0]\n"
    "Order3; OrderProcess; machines := [\"Machine2\",\"Machine3\"]\n"
    "Order3; OrderProcess; durations := [4.0,3.0]\n"
  ;
  using Results = BPMNOS::Rollout::Results;
  auto evaluator = std::make_shared<BPMNOS::Execution::GuidedEvaluator>();

  struct Outcome { double objective; size_t deferrals; };

  // Without evaluation, deferring is valued 0; with the high one, the greedy policy defers whenever it may.
  for ( std::string evaluation : { "", " evaluation=\"1000\"" } ) {
    GIVEN( "Machines which may be deferred before time 4" + evaluation ) {
      const std::regex performer(R"(<bpmn2?:performer([^>]*name="Sequential"[^>]*)/>)");
      std::smatch match;
      REQUIRE( std::regex_search(source, match, performer) );
      const std::string prefix = match.str().substr(1, match.str().find(':') - 1);
      const std::string xml = std::string(match.prefix()) +
        "<" + prefix + ":performer" + match.str(1) + "><" + prefix + ":extensionElements><bpmnos:guidance type=\"entry\"><bpmnos:deferral condition=\"time &lt; 4\"" + evaluation + " /></bpmnos:guidance></" + prefix + ":extensionElements></" + prefix + ":performer>" +
        std::string(match.suffix());
      auto root = XML::XMLObject::createFromString(xml);
      REQUIRE( root );
      auto model = std::make_shared<const BPMNOS::Model::Model>(std::unique_ptr<XML::XMLObject>(root), std::unordered_map<std::string, std::string>{});
      auto provider = std::make_shared<BPMNOS::Execution::StaticDataProvider>(model, csv);

      auto run = [&](BPMNOS::Execution::Controller& controller, std::shared_ptr<Results> results) {
        BPMNOS::Execution::Engine engine(model);
        BPMNOS::Execution::Recorder recorder;
        controller.connect(&engine);
        recorder.subscribe(&engine);
        engine.run(provider->createScenario());
        if ( results ) {
          results->add(engine.getSystemState());
        }
        return Outcome{ (double)engine.getSystemState()->getObjective(), recorder.find(nlohmann::json{{"decision", "deferral"}}).size() };
      };
      auto rollout = [&](std::shared_ptr<Results> baseline, unsigned int candidates, unsigned int repetitions, unsigned int threads) {
        BPMNOS::Rollout::RolloutController<Results> controller(evaluator, baseline, { .candidates = candidates, .repetitions = repetitions, .threads = threads });
        return run(controller, nullptr);
      };

      auto greedyResults = std::make_shared<Results>();
      BPMNOS::Execution::GreedyController greedyController(evaluator);
      auto greedy = run(greedyController, greedyResults);
      REQUIRE( ( greedy.deferrals > 0 ) == !evaluation.empty() );

      for ( unsigned int candidates : { 0u, 1u, 2u } ) {
        THEN( "Rollout with candidates = " + std::to_string(candidates) + " values the greedy decision by the baseline as by a rollout" ) {
          auto single = rollout(greedyResults, candidates, 1, 1);
          auto repeated = rollout(greedyResults, candidates, 2, 1);
          REQUIRE( single.objective >= greedy.objective );
          REQUIRE( single.objective == repeated.objective );
          REQUIRE( single.deferrals == repeated.deferrals );
          REQUIRE( single.objective == rollout(greedyResults, candidates, 1, 4).objective );
          if ( candidates == 1 ) {
            // the only option is the decision the greedy controller takes
            REQUIRE( single.objective == greedy.objective );
            REQUIRE( single.deferrals == greedy.deferrals );
          }
        }
      }
    }
  }
}
