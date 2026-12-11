#include <memory>
#ifdef BAMBU_RAMULATOR_PERIOD_PS
#include <algorithm>
#include <cmath>
#include <cstdio>
#endif

#ifndef CLOCK_PORT_NAME
#error CLOCK_PORT_NAME must be defined
#endif

#ifndef CLOCK_PERIOD
#define CLOCK_PERIOD 2
#endif

#define HALF_CLOCK_PERIOD (CLOCK_PERIOD / 2)

#include <verilated.h>
#if VM_TRACE
#include <verilated_vcd_c.h>
#ifndef VCD_OUT_FILENAME
#error VCD_OUT_FILENAME must be defined
#endif
#endif

#include "Vbambu_testbench.h"

vluint64_t main_time = 0;

double sc_time_stamp()
{
   return main_time;
}

int main(int argc, char** argv, char** env)
{
   Verilated::commandArgs(argc, argv);
   Verilated::debug(0);

   const std::unique_ptr<Vbambu_testbench> top{new Vbambu_testbench{"clocked_bambu_testbench"}};

   main_time = 0;
#if VM_TRACE
   Verilated::traceEverOn(true);
   const std::unique_ptr<VerilatedVcdC> tfp{new VerilatedVcdC};
   top->trace(tfp.get(), 99);
   tfp->set_time_unit("p");
   tfp->set_time_resolution("p");
   tfp->open(VCD_OUT_FILENAME);
#endif
   top->CLOCK_PORT_NAME = 1;
#ifdef BAMBU_RAMULATOR_PERIOD_PS
   const long double half_period = BAMBU_RAMULATOR_PERIOD_PS * 0.5L *
                                   std::pow(10.0L, -12 - Verilated::timeprecision());
   if(half_period < 1)
   {
      std::fprintf(stderr, "Accelerator half-period is below the simulator time precision\n");
      return 1;
   }
   vluint64_t clock_edge = 0, clock_edges = 0;
#endif
   while(!Verilated::gotFinish())
   {
#ifdef BAMBU_RAMULATOR_PERIOD_PS
      Verilated::time(main_time);
      if(main_time == clock_edge)
      {
         top->CLOCK_PORT_NAME = !top->CLOCK_PORT_NAME;
         clock_edge = static_cast<vluint64_t>(std::llround(++clock_edges * half_period));
      }
#else
      top->CLOCK_PORT_NAME = !top->CLOCK_PORT_NAME;
#endif
      top->eval();
#if VM_TRACE
      tfp->dump(main_time);
#endif
#ifdef BAMBU_RAMULATOR_PERIOD_PS
      main_time = top->eventsPending() ? std::min(clock_edge, top->nextTimeSlot()) : clock_edge;
#else
      main_time += HALF_CLOCK_PERIOD;
#endif
   }
#if VM_TRACE
   tfp->dump(main_time);
   tfp->close();
#endif
   top->final();

   return 0;
}
