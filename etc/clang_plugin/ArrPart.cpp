/*
 *
 *        _/_/_/    _/_/   _/    _/ _/_/_/    _/_/
 *       _/   _/ _/    _/ _/_/  _/ _/   _/ _/    _/
 *      _/_/_/  _/_/_/_/ _/  _/_/ _/   _/ _/_/_/_/
 *     _/      _/    _/ _/    _/ _/   _/ _/    _/
 *    _/      _/    _/ _/    _/ _/_/_/  _/    _/
 *
 *  ***********************************************
 *                   PandA Project
 *   URL: https://github.com/ferrandi/PandA-bambu
 *            Politecnico di Milano - DEIB
 *             System Architectures Group
 *  ***********************************************
 *   Copyright (C) 2025-2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/*
 *
 * @author Tommaso Fellegara <tommaso.fellegara@polimi.it>
 *
 */
#ifndef NDEBUG
#define NDEBUG
#endif
// #undef NDEBUG
#include "ArrPart.hpp"
#include "TransformRemarks.hpp"
#include "llvm/IR/Operator.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/raw_ostream.h"
#include <cxxabi.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/Debug.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <set>

#include "debug_print.hpp"

#define CREATE_FATAL_REPORT(msg) (llvm::Twine(msg) + " (" + __func__ + ":" + llvm::Twine(__LINE__) + ")")
#define REPORT_FATAL_ERROR_WITH_REPORT(msg)         \
   do                                               \
   {                                                \
      report_fatal_error(CREATE_FATAL_REPORT(msg)); \
   } while(false)

#if LLVM_VERSION_MAJOR >= 10
#define GET_ARG_PT(fn, i) fn->getArg(i)
#else
#define GET_ARG_PT(fn, i) (&*std::next(fn->arg_begin(), i))
#endif

void printModuleOnFile(Module& M, const std::string& outPath)
{
   std::error_code EC;
   raw_fd_ostream OS(outPath, EC,
#if LLVM_VERSION_MAJOR >= 10
                     sys::fs::OF_None
#else
                     sys::fs::F_None
#endif
   );
   M.print(OS, nullptr);
}

StringRef format_to_string(const PartInfoFormat& f)
{
   switch(f)
   {
      case COMPLETE:
         return "complete";
      case BLOCK:
         return "block";
      case CYCLIC:
         return "cyclic";
      case NONE:
         return "none";
   }
   REPORT_FATAL_ERROR_WITH_REPORT("Invalid Format");
}

std::vector<size_t> getDimsFromArrayType(ArrayType* arrTy)
{
   std::vector<size_t> dims;
   while(arrTy)
   {
      dims.push_back(arrTy->getArrayNumElements());
      arrTy = dyn_cast<ArrayType>(arrTy->getElementType());
   }
   return dims;
}

void initializePartitionScheme(PartitionScheme& scheme, size_t numDims)
{
   scheme.assign(numDims, PartInfo());
}

static void partInfoUnion(PartInfo& a, const PartInfo& b)
{
   if(b.format == PartInfoFormat::NONE)
   {
      return;
   }

   if(a.format == PartInfoFormat::NONE)
   {
      a = b;
   }
   else if(a.format == b.format)
   {
      a.factor = std::max(a.factor, b.factor);
   }
   else
   {
      REPORT_FATAL_ERROR_WITH_REPORT(llvm::Twine("Conflicting partitioning formats on the same memory: (") +
                                     format_to_string(a.format) + ", " + format_to_string(b.format) + ")");
   }
}

void setPartitionInfo(PartitionScheme& scheme, const PartInfo& p, uint64_t dim)
{
   partInfoUnion(scheme[dim], p);
}

[[nodiscard]] uint64_t getNumPartitionsFromScheme(const PartitionScheme& scheme)
{
   uint64_t numPartitions = 1;
   for(const auto& partInfo : scheme)
   {
      if(partInfo.format != PartInfoFormat::NONE)
      {
         numPartitions *= partInfo.factor;
      }
   }
   return numPartitions;
}

[[nodiscard]] std::vector<size_t> getPartitionedDimsFromScheme(const std::vector<size_t>& origDims,
                                                               const PartitionScheme& scheme)
{
   if(origDims.size() != scheme.size())
   {
      REPORT_FATAL_ERROR_WITH_REPORT("Inconsistent dimensions and partition scheme sizes");
   }

   std::vector<size_t> partitionedDims;
   for(size_t i = 0; i < scheme.size(); i++)
   {
      assert(scheme[i].format == NONE || scheme[i].format == CYCLIC || scheme[i].format == BLOCK ||
             scheme[i].format == COMPLETE);
      const auto dimSize = origDims[i];
      if(scheme[i].format != PartInfoFormat::NONE)
      {
         partitionedDims.push_back(dimSize / scheme[i].factor);
      }
      else
      {
         partitionedDims.push_back(dimSize);
      }
   }
   return partitionedDims;
}

/*
 * @brief Get the base type of an array type (i.e., the type of the elements of the innermost dimension,
 * e.g [4 x [3 x i32]] -> i32)
 *
 * @param t: the array type
 */
Type* getArrayBaseType(Type* t)
{
   while(auto* arrTy = dyn_cast<ArrayType>(t))
   {
      t = arrTy->getArrayElementType();
   }
   return t;
}

[[nodiscard]] ArrayType* getPartitionedTypeFromDims(Type* originalType, const std::vector<size_t>& dims)
{
   Type* t = getArrayBaseType(originalType);
   for(size_t i = 0; i < dims.size(); i++)
   {
      t = ArrayType::get(t, dims[dims.size() - 1 - i]);
   }
   return cast<ArrayType>(t);
}

[[nodiscard]] std::string toStringWithPartitionScheme(const Value* value, const PartitionScheme& scheme)
{
   std::string s;
   llvm::raw_string_ostream os(s);
   value->print(os);
   os << " => ";
   for(size_t i = 0; i < scheme.size(); i++)
   {
      os << "[" << format_to_string(scheme[i].format) << ", " << scheme[i].factor << "]";
      if(i < scheme.size() - 1)
      {
         os << "; ";
      }
   }
   return os.str();
}

void PartInfo::validatePartitionFactor(uint64_t numMemoriesArg, uint64_t dimSize)
{
   if(numMemoriesArg == 0 || numMemoriesArg > dimSize)
   {
      REPORT_FATAL_ERROR_WITH_REPORT("The factor of array partition should be greater than 0 and less than or equal to the size "
                                     "of the dimension");
   }
}

PartInfo::PartInfo(size_t formatArg, size_t numMemoriesArg, size_t dimSize)
{
   switch(formatArg)
   {
      case 0:
         format = PartInfoFormat::COMPLETE;
         factor = dimSize;
         break;
      case 1:
         validatePartitionFactor(numMemoriesArg, dimSize);
         format = PartInfoFormat::BLOCK;
         factor = numMemoriesArg;
         break;
      case 2:
         validatePartitionFactor(numMemoriesArg, dimSize);
         format = PartInfoFormat::CYCLIC;
         factor = numMemoriesArg;
         break;
      default:
         REPORT_FATAL_ERROR_WITH_REPORT("Incorrect partition format");
   }
}

void FnPartInfo::remap(ValueToValueMapTy& vMap)
{
   for(auto& argPartInfo : args)
   {
      auto* arg = argPartInfo.arg;
      auto* argRemapped = cast<Argument>(vMap.lookup(arg));
      argPartInfo.arg = argRemapped;
   }

   for(auto& allocPartInfo : allocs)
   {
      auto* alloc = allocPartInfo.inst;
      auto* allocRemapped = cast<AllocaInst>(vMap.lookup(alloc));
      allocPartInfo.inst = allocRemapped;
   }

   errBB = cast_or_null<BasicBlock>(vMap.lookup(errBB));
}

FnPartInfo& getFnInfoOrDie(StringMap<FnPartInfo>& table, StringRef fnName)
{
   auto it = table.find(fnName);
   if(it == table.end())
   {
      REPORT_FATAL_ERROR_WITH_REPORT("Function not found " + fnName);
   }
   return it->second;
}

/// Parses a comma separated list of array dimensions.
/// The `array_dims` attribute is absent for every non-array parameter, in which case pugixml
/// hands us an empty string: that is not an error, it just means there is nothing to partition
static std::vector<size_t> getDimsFromString(const std::string& dimsStr)
{
   std::vector<size_t> dims;
   StringRef rest(dimsStr);
   while(!rest.empty())
   {
      const auto parts = rest.split(',');
      rest = parts.second;
      size_t dimSize = 0;
      if(parts.first.trim().getAsInteger(10, dimSize))
      {
         REPORT_FATAL_ERROR_WITH_REPORT("Malformed array_dims entry `" + parts.first + "` in `" +
                                        StringRef(dimsStr) + "`");
      }
      dims.push_back(dimSize);
   }
   return dims;
}

static void partsInfoUnion(std::vector<std::vector<PartInfo>*>& parts)
{
   if(parts.empty())
   {
      return;
   }

   std::vector<PartInfo> tmpParts(*parts[0]);
   for(const std::vector<PartInfo>* partsInfo : parts)
   {
      if(partsInfo->size() != tmpParts.size())
      {
         REPORT_FATAL_ERROR_WITH_REPORT("Array partition propagated between memories of different rank");
      }
      for(size_t i = 0; i < tmpParts.size(); i++)
      {
         partInfoUnion(tmpParts[i], (*partsInfo)[i]);
      }
   }

   for(std::vector<PartInfo>* partsInfo : parts)
   {
      *partsInfo = tmpParts;
   }
}

/// Walks back through whole-array GEPs and bitcasts to the memory a pointer refers to.
/// Returns nullptr when the pointer addresses only a part of the memory (or its origin is unknown).
Value* getWholeArrayBase(Value* v)
{
   while(!isa<AllocaInst>(v) && !isa<Argument>(v) && !isa<GlobalVariable>(v))
   {
      auto* gep = dyn_cast<GEPOperator>(v);
      if(gep && gep->hasAllZeroIndices())
      {
         v = gep->getPointerOperand();
      }
      else if(isa<BitCastOperator>(v))
      {
         v = cast<BitCastOperator>(v)->getOperand(0);
      }
      else
      {
         return nullptr;
      }
   }
   return v;
}

/// Down: formal arguments of the (tracked) callees receiving `ptr` as a whole array. Any other user
/// (loads, stores, GEPs to an element) addresses a part of the memory, so it is not an edge.
static void pushCalleeArgs(Value* ptr, const std::set<Function*>& tracked, std::vector<Value*>& out)
{
   for(Use& use : ptr->uses())
   {
      User* user = use.getUser();
      if(auto* callInst = dyn_cast<CallInst>(user))
      {
         Function* calledFn = callInst->getCalledFunction();
         const auto idxParam = use.getOperandNo();
         if(tracked.count(calledFn) && tracked.count(callInst->getFunction()) && idxParam < calledFn->arg_size())
         {
            out.push_back(GET_ARG_PT(calledFn, idxParam));
         }
      }
      else if(isa<BitCastOperator>(user))
      {
         pushCalleeArgs(user, tracked, out);
      }
      else if(auto* gep = dyn_cast<GEPOperator>(user))
      {
         if(gep->hasAllZeroIndices())
         {
            pushCalleeArgs(gep, tracked, out);
         }
      }
   }
}

/// Up: memories the (tracked) callers pass as whole array to the argument `arg`.
static void pushCallerMemories(Argument* arg, const std::set<Function*>& tracked, std::vector<Value*>& out)
{
   Function* fn = arg->getParent();
   for(User* user : fn->users())
   {
      auto* callInst = dyn_cast<CallInst>(user);
      if(!callInst || callInst->getCalledFunction() != fn || !tracked.count(callInst->getFunction()))
      {
         continue;
      }

      auto* base = getWholeArrayBase(callInst->getArgOperand(arg->getArgNo()));
      if(base == nullptr)
      {
         llvm::errs() << "[ARR_PART] call: ";
         callInst->print(llvm::errs());
         llvm::errs() << "\n";
         REPORT_FATAL_ERROR_WITH_REPORT(
             "Array partitioning: parameter " + Twine(getOrigIndex(*fn, arg->getArgNo())) + " of " +
             getDemangled(fn->getName().str()) +
             " is partitioned, so every call must pass it a whole array, but the call in " +
             getDemangled(callInst->getFunction()->getName().str()) +
             " passes a part of an array (e.g. &A[i] or a row A[i]) or a pointer whose array is unknown at compile "
             "time (selected through a phi/select, or loaded from memory)");
      }
      out.push_back(base);
   }
}

size_t getOrigIndex(const Function& F, unsigned argNo)
{
#if PANDA_LLVM_CLANG_MAJOR >= 5
   const auto attr = F.getAttributes().getParamAttr(argNo, "bambu.orig_index");
#else
   const auto attr = F.getAttributes().getAttribute(argNo + 1, "bambu.orig_index");
#endif
   size_t index;
   // getAsInteger returns true on error (empty value, trailing characters)
   if(!attr.isStringAttribute() || attr.getValueAsString().getAsInteger(10, index))
   {
      return argNo;
   }
   return index;
}

/// The architecture.xml entry describing the parameter bound to `arg`. The parameters are listed with their
/// position in the source signature: when an earlier pass removed some arguments (DeadArgumentElimination), that
/// position is the one recorded in the bambu.orig_index attribute, not the current argument number.
static pugi::xml_node getParamNode(const ArrPartCtx& arrPartCtx, const Argument* arg)
{
   const std::string fnName = arg->getParent()->getName().str();
   const auto paramIndex = std::to_string(getOrigIndex(*arg->getParent(), arg->getArgNo()));
   auto nodeFn = arrPartCtx.doc->child("module").find_child_by_attribute("function", "symbol", fnName.c_str());
   auto nodeParam = nodeFn.child("parameters").find_child_by_attribute("parameter", "index", paramIndex.c_str());
   if(nodeParam.empty())
   {
      REPORT_FATAL_ERROR_WITH_REPORT("Parameter " + Twine(paramIndex) + " (argument " + Twine(arg->getArgNo()) +
                                     ") of " + fnName + " not found in architecture.xml");
   }
   return nodeParam;
}

uint64_t getParamElemSizeInBytes(const ArrPartCtx& arrPartCtx, const Argument* arg)
{
   const std::string fnName = arg->getParent()->getName().str();
   const auto paramIndex = std::to_string(getOrigIndex(*arg->getParent(), arg->getArgNo()));
   auto nodeFn = arrPartCtx.doc->child("module").find_child_by_attribute("function", "symbol", fnName.c_str());
   auto nodeParam = nodeFn.child("parameters").find_child_by_attribute("parameter", "index", paramIndex.c_str());
   const auto elemCount = nodeParam.attribute("elem_count").as_ullong();
   const auto size = nodeParam.attribute("size_in_bytes").as_ullong();
   if(nodeParam.empty() || elemCount == 0 || size % elemCount != 0)
   {
      return 0;
   }
   return size / elemCount;
}

static PartitionScheme& getOrCreateScheme(ArrPartCtx& arrPartCtx, Value* v)
{
   if(auto* arg = dyn_cast<Argument>(v))
   {
      StringRef fnName = arg->getParent()->getName();
      auto& args = arrPartCtx.fnTable.try_emplace(fnName, arg->getParent()).first->second.args;
      auto argPartInfoIt = findPartInfoInContainer(arg, args);
      if(argPartInfoIt != args.end())
      {
         return argPartInfoIt->scheme;
      }

      auto nodeParam = getParamNode(arrPartCtx, arg);
      std::string argName = nodeParam.attribute("bundle").as_string();
      std::vector<size_t> dims = getDimsFromString(nodeParam.attribute("array_dims").as_string());
      LLVM_DEBUG(dbgs() << "[ARR_PART] Inserting the arg `" << argName << "` of " << fnName << "\n");
      args.push_back(ArgPartInfo(argName, arg, dims));
      return args.back().scheme;
   }

   if(auto* alloc = dyn_cast<AllocaInst>(v))
   {
      auto& allocs = arrPartCtx.fnTable.try_emplace(alloc->getFunction()->getName(), alloc->getFunction())
                         .first->second.allocs;
      auto allocPartInfoIt = llvm::find_if(allocs, [&](const AllocaPartInfo& a) { return a.inst == alloc; });
      if(allocPartInfoIt != allocs.end())
      {
         return allocPartInfoIt->scheme;
      }
      LLVM_DEBUG(dbgs() << "[ARR_PART] Inserting the alloc "; alloc->print(dbgs()); dbgs() << "\n");
      allocs.push_back(AllocaPartInfo(alloc));
      return allocs.back().scheme;
   }

   auto* globVar = cast<GlobalVariable>(v);
   auto& globalVars = arrPartCtx.globalVars;
   auto globVarPartInfoIt = llvm::find_if(globalVars, [&](const GlobalPartInfo& g) { return g.var == globVar; });
   if(globVarPartInfoIt != globalVars.end())
   {
      return globVarPartInfoIt->scheme;
   }
   LLVM_DEBUG(dbgs() << "[ARR_PART] Inserting the global variable " << globVar->getName() << "\n");
   globalVars.push_back(GlobalPartInfo(globVar));
   return globalVars.back().scheme;
}

/// How the user wrote `mem`, for an error message: a parameter, a local array or a global array.
static std::string describeMemory(const Value* mem)
{
   if(const auto* arg = dyn_cast<Argument>(mem))
   {
      const Function& fn = *arg->getParent();
#if PANDA_LLVM_CLANG_MAJOR >= 5
      const auto attr = fn.getAttributes().getParamAttr(arg->getArgNo(), "bambu.orig_name");
#else
      const auto attr = fn.getAttributes().getAttribute(arg->getArgNo() + 1, "bambu.orig_name");
#endif
      const std::string name = attr.isStringAttribute() ? "`" + attr.getValueAsString().str() + "` " : "";
      return "parameter " + name + "(position " + std::to_string(getOrigIndex(fn, arg->getArgNo())) + ") of " +
             getDemangled(fn.getName().str());
   }
   if(const auto* alloc = dyn_cast<AllocaInst>(mem))
   {
      const std::string name = alloc->hasName() ? "`" + alloc->getName().str() + "` " : "";
      return "local array " + name + "in " + getDemangled(alloc->getFunction()->getName().str());
   }
   return "global array `" + mem->getName().str() + "`";
}

/**
 * Every memory aliased through a chain of calls (towards callers and callees, at any depth) must share
 * the same partition scheme: the connected components of the alias graph are computed starting from
 * the memories with a partition request, and the schemes of each component are merged.
 */
void diffuseArrPartConfigs(ArrPartCtx& arrPartCtx)
{
   Module& M = *arrPartCtx.topFn->getParent();
   std::set<Function*> tracked;
   for(const auto& fnName : arrPartCtx.invTopSortFns)
   {
      // Declarations have no body (nor architecture.xml entry): nothing to propagate through them
      Function* fn = M.getFunction(fnName);
      if(fn && !fn->isDeclaration())
      {
         tracked.insert(fn);
      }
   }

   // The memories with a partition request, copied out: getOrCreateScheme below adds the memories reached by
   // diffusion to fnTable and globalVars, which must neither invalidate this loop nor become requests themselves.
   std::vector<Value*> requestedMemories;
   for(auto& entry : arrPartCtx.fnTable)
   {
      // A request in a function the top function never calls is ignored: CSROA never visits it
      if(!tracked.count(entry.second.fnOriginal))
      {
         if(transform_remarks::enabled() && entry.second.fnOriginal)
         {
            const auto fn = entry.second.fnOriginal;
            const auto ignored = [&](const Value* mem, const Instruction* at) {
               transform_remarks::emit("array-partition", fn, at,
                                       "the array partitioning of " + describeMemory(mem) +
                                           " is ignored: the top function never calls '" +
                                           transform_remarks::functionName(*fn) + "'");
            };
            for(const auto& argPartInfo : entry.second.args)
            {
               ignored(argPartInfo.arg, nullptr);
            }
            for(const auto& allocPartInfo : entry.second.allocs)
            {
               ignored(allocPartInfo.inst, allocPartInfo.inst);
            }
         }
         continue;
      }
      for(const auto& argPartInfo : entry.second.args)
      {
         requestedMemories.push_back(argPartInfo.arg);
      }
      for(const auto& allocPartInfo : entry.second.allocs)
      {
         requestedMemories.push_back(allocPartInfo.inst);
      }
   }

   for(const auto& globalPartInfo : arrPartCtx.globalVars)
   {
      requestedMemories.push_back(globalPartInfo.var);
   }

   std::set<Value*> valuesVisited;
   for(Value* requested : requestedMemories)
   {
      if(!valuesVisited.insert(requested).second)
      {
         continue;
      }

      std::vector<Value*> component;
      std::vector<Value*> worklist{requested};
      while(!worklist.empty())
      {
         Value* node = worklist.back();
         worklist.pop_back();
         component.push_back(node);

         std::vector<Value*> neighbors;
         pushCalleeArgs(node, tracked, neighbors);
         if(auto* arg = dyn_cast<Argument>(node))
         {
            pushCallerMemories(arg, tracked, neighbors);
         }
         for(Value* neighbor : neighbors)
         {
            if(valuesVisited.insert(neighbor).second)
            {
               worklist.push_back(neighbor);
            }
         }
      }

      LLVM_DEBUG(dbgs() << "\n[ARR_PART] Diffusing over " << component.size() << " memories from ";
                 requested->print(dbgs()); dbgs() << "\n");
      // Create all the entries first: inserting would invalidate the pointers to the schemes
      for(Value* v : component)
      {
         getOrCreateScheme(arrPartCtx, v);
      }
      // Same memory, same shape: partsInfoUnion would stop on a mismatch too, but without saying which memories
      const size_t rank = getOrCreateScheme(arrPartCtx, component.front()).size();
      for(Value* v : component)
      {
         const size_t otherRank = getOrCreateScheme(arrPartCtx, v).size();
         if(otherRank != rank)
         {
            REPORT_FATAL_ERROR_WITH_REPORT(
                "Array partitioning: " + describeMemory(component.front()) + " (" + std::to_string(rank) +
                " dimensions) and " + describeMemory(v) + " (" + std::to_string(otherRank) +
                " dimensions) are the same memory, passed through a call, so they must have the same dimensions. "
                "Declare the parameter as an array with the dimensions of the array passed to it (e.g. "
                "`int res[16]` instead of `int* res`)");
         }
      }
      std::vector<std::vector<PartInfo>*> parts;
      for(Value* v : component)
      {
         parts.push_back(&getOrCreateScheme(arrPartCtx, v));
      }
      partsInfoUnion(parts);
   }
}

/// Applies a partition request to the dimension `dim` of `mem` (1-indexed), or to all its dimensions when `dim` is 0
static void setPartitionByDim(ArrPartCtx& arrPartCtx, Value* mem, const std::vector<size_t>& completeDims,
                              uint64_t format, uint64_t numMemories, uint64_t dim)
{
   if(dim > completeDims.size())
   {
      REPORT_FATAL_ERROR_WITH_REPORT("The dim attribute should be between 0 and the dimensions of the array");
   }
   const uint64_t firstDim = dim == 0 ? 0 : dim - 1;
   const uint64_t endDim = dim == 0 ? completeDims.size() : dim;
   if(firstDim == endDim)
   {
      return;
   }

   auto& scheme = getOrCreateScheme(arrPartCtx, mem);
   for(uint64_t idxDim = firstDim; idxDim < endDim; idxDim++)
   {
      auto conf = PartInfo(format, numMemories, completeDims[idxDim]);
      LLVM_DEBUG(llvm::dbgs() << "[ARR_PART] Part conf: " << conf.to_string() << "\n");
      setPartitionInfo(scheme, conf, idxDim);
   }
}

static bool isArgPartitionable(const Argument* arg)
{
   return arg->getType()->isPointerTy();
}

static void setArrPartArg(ArrPartCtx& arrPartCtx, Argument* arg, uint64_t format, uint64_t numMemories, uint64_t dim)
{
   if(!isArgPartitionable(arg))
   {
      REPORT_FATAL_ERROR_WITH_REPORT("Trying to partition a function argument that is not an array");
   }
   const auto completeDims = getDimsFromString(getParamNode(arrPartCtx, arg).attribute("array_dims").as_string());
   setPartitionByDim(arrPartCtx, arg, completeDims, format, numMemories, dim);
}

static void setArrPartAlloca(ArrPartCtx& arrPartCtx, AllocaInst* allocaInst, uint64_t format, uint64_t numMemories,
                             uint64_t dim)
{
   auto* completeTy = dyn_cast<ArrayType>(allocaInst->getAllocatedType());
   if(completeTy == nullptr)
   {
      REPORT_FATAL_ERROR_WITH_REPORT("Trying to partition a local value that is not an array");
   }
   setPartitionByDim(arrPartCtx, allocaInst, getDimsFromArrayType(completeTy), format, numMemories, dim);
}

static void setArrPartGlobalVar(ArrPartCtx& arrPartCtx, GlobalVariable* globalVar, uint64_t format,
                                uint64_t numMemories, uint64_t dim)
{
   auto* completeTy = dyn_cast<ArrayType>(globalVar->getValueType());
   if(!globalVar->getType()->isPointerTy() || completeTy == nullptr)
   {
      REPORT_FATAL_ERROR_WITH_REPORT("Trying to partition a global variable that is not an array");
   }
   setPartitionByDim(arrPartCtx, globalVar, getDimsFromArrayType(completeTy), format, numMemories, dim);
}

/**
 * Functions to check the assumptions of the pass
 */
bool isArrPartFunctionPresent(Module& M)
{
   Function* builtinArrPartFun = M.getFunction(BAMBU_CSROA_PARTITION_FUN_NAME);
   if(!builtinArrPartFun)
   {
      LLVM_DEBUG(dbgs() << "[ARR_PART] No elements to partition\n");
      return false;
   }
   return true;
}

static void inverseTopologicalSort(Function* fn, std::vector<std::string>& workQueue, std::set<Function*>& visited)
{
   // Marked before visiting the callees, otherwise a recursive call never terminates
   visited.insert(fn);
   for(auto& bb : *fn)
   {
      for(auto& inst : bb)
      {
         if(auto* callInst = dyn_cast<CallInst>(&inst))
         {
            Function* calledFn = callInst->getCalledFunction();
            if(!calledFn || calledFn->isIntrinsic() || calledFn->getName() == BAMBU_CSROA_PARTITION_FUN_NAME ||
               visited.count(calledFn))
            {
               continue;
            }

            inverseTopologicalSort(calledFn, workQueue, visited);
         }
      }
   }

   workQueue.push_back(fn->getName().str());
}

void populateArrPartCtx(Module& M, ArrPartCtx& arrPartCtx)
{
   std::set<Function*> visited;
   inverseTopologicalSort(arrPartCtx.topFn, arrPartCtx.invTopSortFns, visited);

   LLVM_DEBUG(dbgs() << "[ARR_PART] Builtin Array Partitioning Function Use Analysis\n");
   Function* builtinArrPartFun = M.getFunction(BAMBU_CSROA_PARTITION_FUN_NAME);
   for(User* builtinUser : builtinArrPartFun->users())
   {
      auto* callInst = cast<CallInst>(builtinUser);
      auto fnName = callInst->getFunction()->getName();
      LLVM_DEBUG(dbgs() << "\n[ARR_PART] Builtin Call "; callInst->print(dbgs()); dbgs() << " in " << fnName << "\n");

      auto* memToPartition = callInst->getOperand(0)->stripPointerCasts();
      uint64_t formatArg = cast<ConstantInt>(callInst->getOperand(1))->getZExtValue();

      // This is the real number of memories only for cyclic and block array partition type
      uint64_t numMemoriesArg = cast<ConstantInt>(callInst->getOperand(2))->getZExtValue();

      // Remember that if dimArg = 0 => partition all the dimensions with that specific type
      uint64_t dimArg = cast<ConstantInt>(callInst->getOperand(3))->getZExtValue();

      if(auto* arg = dyn_cast<Argument>(memToPartition))
      {
         setArrPartArg(arrPartCtx, arg, formatArg, numMemoriesArg, dimArg);
      }
      else if(auto* alloc = dyn_cast<AllocaInst>(memToPartition))
      {
         setArrPartAlloca(arrPartCtx, alloc, formatArg, numMemoriesArg, dimArg);
      }
      else if(auto* global = dyn_cast<GlobalVariable>(memToPartition))
      {
         setArrPartGlobalVar(arrPartCtx, global, formatArg, numMemoriesArg, dimArg);
      }
      else
      {
         REPORT_FATAL_ERROR_WITH_REPORT(
             "The array partition variable should be an Argument or a local array or a global array");
      }
   }
}

void describeArrPartRequests(const ArrPartCtx& ctx)
{
   if(!ctx.globalVars.empty())
   {
      dbgs() << "Global Vars:\n";
   }

   for(const auto& globalVar : ctx.globalVars)
   {
      dbgs() << "  " << globalVar.to_string() << "\n";
   }

   for(auto it = ctx.fnTable.begin(), end = ctx.fnTable.end(); it != end; it++)
   {
      StringRef fnName = it->first();
      const auto& fnPartInfo = it->second;
      dbgs() << "Function " << fnName << "\n";
      if(!fnPartInfo.args.empty())
      {
         dbgs() << "  Arguments:\n";
      }

      for(const auto& arg : fnPartInfo.args)
      {
         dbgs() << "    " << arg.argName << ": " << arg.to_string() << "\n";
      }

      if(!fnPartInfo.allocs.empty())
      {
         dbgs() << "  Allocs:\n";
      }

      for(const auto& alloc : fnPartInfo.allocs)
      {
         dbgs() << "  " << alloc.to_string() << "\n";
      }
      dbgs() << "\n";
   }
}

// ==================================================================================
// architecture.xml rewriting
//
// A partitioned parameter becomes one bundle and one parameter entry per bank, so the
// interface bambu builds from architecture.xml matches the signature CSROA produced.
// ==================================================================================
namespace
{
   /// The baseType is expected to be in the form of type*, like float* or int*
   std::string getOriginalType(const std::string& baseType, const ArgPartInfo& argPartInfo)
   {
      // In this way, it builds something like float (*) or int (*)
      std::string originalTy = baseType.substr(0, baseType.find('*')) + " (*)";
      const auto& originalTypeDims = argPartInfo.getOrigTypeDims();

      for(size_t i = 1; i < originalTypeDims.size(); i++)
      {
         const auto& partInfo = argPartInfo.scheme[i];
         switch(partInfo.format)
         {
            case COMPLETE:
               break;
            case BLOCK:
            case CYCLIC:
               originalTy += "[" + std::to_string(originalTypeDims[i] / partInfo.factor) + "]";
               break;
            case PartInfoFormat::NONE:
               originalTy += "[" + std::to_string(originalTypeDims[i]) + "]";
               break;
            default:
               REPORT_FATAL_ERROR_WITH_REPORT("Incorrect partition format");
         }
      }

      return originalTy;
   }

   void createBundleEntryPartition(pugi::xml_node& bundlesNode, const pugi::xml_node& origBundleNode,
                                   const std::string& name, const std::string& includes)
   {
      auto newBundle = bundlesNode.append_child("bundle");

      std::string oldMode = origBundleNode.attribute("mode").as_string();
      newBundle.append_attribute("mode").set_value(
          includes.find("hls_stream.h") != std::string::npos ? "fifo" : oldMode.c_str());
      newBundle.append_attribute("name").set_value(name.c_str());
   }

   bool isCompletelyPartitioned(const ArgPartInfo& argPartInfo)
   {
      return !argPartInfo.scheme.empty() && llvm::all_of(argPartInfo.scheme, [](const PartInfo& partInfo) {
         return partInfo.format == PartInfoFormat::COMPLETE;
      });
   }

   bool isScalarPartitionInterfaceMode(const std::string& mode)
   {
      return mode == "none" || mode == "ptrdefault" || mode == "handshake" || mode == "valid" || mode == "ovalid" ||
             mode == "acknowledge";
   }

   void createParameterEntryPartition(pugi::xml_node& paramsNode, const std::string& name, uint64_t elemCount,
                                      const std::string& includes, uint64_t index,
                                      const std::string& original_type, uint64_t sizeInBytes,
                                      const std::string& type)
   {
      auto newParamNode = paramsNode.append_child("parameter");

      newParamNode.append_attribute("bundle").set_value(name.c_str());
      newParamNode.append_attribute("elem_count").set_value(elemCount);
      newParamNode.append_attribute("includes").set_value(includes.c_str());
      newParamNode.append_attribute("index").set_value(index);
      newParamNode.append_attribute("original_typename").set_value(original_type.c_str());
      newParamNode.append_attribute("port").set_value(name.c_str());
      newParamNode.append_attribute("size_in_bytes").set_value(sizeInBytes);
      newParamNode.append_attribute("typename").set_value(type.c_str());
   }

   void createFnPartNode(const pugi::xml_node& origFnNode, pugi::xml_node& fnXml, StringRef topFnName,
                         const std::vector<ArgPartInfo>& objs)
   {
      fnXml.append_attribute("csroa").set_value(true);
      fnXml.append_attribute("name").set_value(topFnName.str().c_str());
      fnXml.append_attribute("symbol").set_value(topFnName.str().c_str());
      for(const auto& attr : origFnNode.attributes())
      {
         const auto attrName = attr.name();
         if(strcmp(attrName, "name") == 0 || strcmp(attrName, "symbol") == 0 || strcmp(attrName, "original") == 0)
         {
            continue;
         }
         fnXml.append_attribute(attrName).set_value(attr.value());
      }

      auto origBundles = origFnNode.child("bundles");
      auto origParms = origFnNode.child("parameters");

      auto bundles = fnXml.append_child("bundles");
      auto parms = fnXml.append_child("parameters");

      uint64_t idxParmCsroa = 0;
      for(uint64_t idxOrig = 0;; idxOrig++)
      {
         auto parmNodeCsroa = origParms.find_child_by_attribute("parameter", "index", std::to_string(idxOrig).c_str());
         auto bundleNodeCsroa =
             origBundles.find_child_by_attribute("bundle", "name", parmNodeCsroa.attribute("bundle").as_string());
         if(!parmNodeCsroa || !bundleNodeCsroa)
         {
            break;
         }

         std::string bundle = parmNodeCsroa.attribute("bundle").as_string();
         uint64_t storedElemCount = parmNodeCsroa.attribute("elem_count").as_ullong();
         std::string includes = parmNodeCsroa.attribute("includes").as_string();
         std::string storedOriginalType = parmNodeCsroa.attribute("original_typename").as_string();
         uint64_t storedSizeInBytes = parmNodeCsroa.attribute("size_in_bytes").as_ullong();
         std::string type = parmNodeCsroa.attribute("typename").as_string();

         auto obj = llvm::find_if(objs, [&](const ArgPartInfo& a) { return a.argName == bundle; });
         if(obj != objs.end())
         {
            const std::string bundleMode = bundleNodeCsroa.attribute("mode").as_string();
            if(isScalarPartitionInterfaceMode(bundleMode) && !isCompletelyPartitioned(*obj))
            {
               REPORT_FATAL_ERROR_WITH_REPORT(llvm::Twine("Interface mode '") + bundleMode +
                                              "' on array-partitioned parameter '" + bundle +
                                              "' is supported only with complete partitioning of all array dimensions");
            }
            if(storedElemCount == 0)
            {
               REPORT_FATAL_ERROR_WITH_REPORT(llvm::Twine("architecture.xml parameter '") + bundle +
                                              "' of an array-partitioned function has no usable elem_count attribute");
            }
            uint64_t elemCount = storedElemCount / obj->getNumPartitions();
            std::string originalType = getOriginalType(type, *obj);

            for(uint64_t numPartition = 0; numPartition < obj->getNumPartitions(); numPartition++)
            {
               std::string namePartition = bundle + "_" + std::to_string(numPartition);
               createBundleEntryPartition(bundles, bundleNodeCsroa, namePartition, includes);
               createParameterEntryPartition(parms, namePartition, elemCount, includes, idxParmCsroa, originalType,
                                             storedSizeInBytes / storedElemCount * elemCount, type);
               idxParmCsroa += 1;
            }
         }
         else
         {
            auto copy = parms.append_copy(parmNodeCsroa);
            copy.attribute("index").set_value(idxParmCsroa);
            copy.remove_attribute("array_dims");
            bundles.append_copy(bundleNodeCsroa);
            idxParmCsroa += 1;
         }
      }
   }
} // namespace

void modifyXMLModule(ArrPartCtx& arrPartCtx, const std::string& outdirName)
{
   LLVM_DEBUG(llvm::dbgs() << "[CSROA] Modify architecture.xml file\n");
   auto& doc = *arrPartCtx.doc;
   auto xmlModule = doc.child("module");
   std::vector<pugi::xml_node> functions(xmlModule.begin(), xmlModule.end());

   for(auto& f : functions)
   {
      const std::string symbol = f.attribute("symbol").as_string();
      auto fnInfoIt = arrPartCtx.fnTable.find(symbol);
      if(fnInfoIt == arrPartCtx.fnTable.end() || fnInfoIt->second.args.empty())
      {
         continue;
      }

      auto& fnInfo = fnInfoIt->second;
      pugi::xml_node& origFnNode = f;
      if(symbol == arrPartCtx.topFn->getName())
      {
         LLVM_DEBUG(llvm::dbgs() << "[CSROA] Update top function " << symbol << "\n");
         std::string nameFnOriginal = "original_" + std::string(symbol);
         origFnNode.attribute("name").set_value(nameFnOriginal.c_str());
         origFnNode.attribute("symbol").set_value(nameFnOriginal.c_str());
         origFnNode.append_attribute("original").set_value(true);
      }

      auto fnPartNode = xmlModule.append_child("function");
      createFnPartNode(origFnNode, fnPartNode, symbol, fnInfo.args);

      for(auto& parm : origFnNode.child("parameters").children("parameter"))
      {
         std::string parmName = parm.attribute("bundle").as_string();

         auto argPartInfoIt =
             llvm::find_if(fnInfo.args, [&](const ArgPartInfo& argPartInfo) { return argPartInfo.argName == parmName; });
         if(argPartInfoIt == fnInfo.args.end())
         {
            continue;
         }

         std::string arrayPartitionTypesValue;
         std::string arrayPartitionFactorsValue;
         for(size_t i = 0; i < argPartInfoIt->scheme.size(); i++)
         {
            if(i > 0)
            {
               arrayPartitionTypesValue += ",";
               arrayPartitionFactorsValue += ",";
            }
            const auto& partInfo = argPartInfoIt->scheme[i];
            arrayPartitionTypesValue += format_to_string(partInfo.format).str();
            arrayPartitionFactorsValue += std::to_string(partInfo.factor);
         }
         parm.append_attribute("array_partition_types").set_value(arrayPartitionTypesValue.c_str());
         parm.append_attribute("array_partition_factors").set_value(arrayPartitionFactorsValue.c_str());
      }
   }

   LLVM_DEBUG(dbgs() << "[CSROA] Saving the new architecture.xml\n");
   const auto arch_filename = outdirName + "/architecture.xml";
   doc.save_file(arch_filename.c_str(), "  ", pugi::format_indent | pugi::format_no_empty_element_tags);
}

bool appendElemSpecializationXml(ArrPartCtx& arrPartCtx, const Function& f0, const std::string& specName,
                                 std::vector<ElemSpecXmlParam>& params)
{
   // Without an architecture.xml entry the names come from the IR, and the offsets follow every parameter.
   const auto fallback = [&]() {
      size_t next = 0;
      for(unsigned i = 0; i < f0.arg_size(); ++i)
      {
         next = std::max(next, getOrigIndex(f0, i) + 1);
      }
      for(auto& param : params)
      {
#if PANDA_LLVM_CLANG_MAJOR >= 5
         const auto attr = f0.getAttributes().getParamAttr(param.argNo, "bambu.orig_name");
#else
         const auto attr = f0.getAttributes().getAttribute(param.argNo + 1, "bambu.orig_name");
#endif
         param.bundle = attr.isStringAttribute() ? attr.getValueAsString().str() : "arg" + std::to_string(param.argNo);
         param.offsetBundle = param.bundle + "_offset";
         param.offsetSourceIndex = next++;
      }
      return false;
   };

   auto xmlModule = arrPartCtx.doc->child("module");
   const auto sourceNode = [&](const std::string& symbol) {
      for(auto fn : xmlModule.children("function"))
      {
         if(symbol == fn.attribute("symbol").as_string() && !fn.attribute("csroa"))
         {
            return fn;
         }
      }
      return pugi::xml_node();
   };

   // The signature of f0 as architecture.xml lists it. When f0 is the partitioned version of a function, that is
   // the entry modifyXMLModule would write for it, built here from the source entry the same way.
   pugi::xml_node spec;
   for(auto& entry : arrPartCtx.fnTable)
   {
      if(entry.second.fnPartitioned != &f0)
      {
         continue;
      }
      const auto src = sourceNode(entry.getKey().str());
      if(!src)
      {
         return fallback();
      }
      spec = xmlModule.append_child("function");
      createFnPartNode(src, spec, specName, entry.second.args);
      spec.remove_attribute("csroa");
      break;
   }
   if(!spec)
   {
      const auto src = sourceNode(f0.getName().str());
      if(!src)
      {
         return fallback();
      }
      spec = xmlModule.append_copy(src);
      spec.attribute("name").set_value(specName.c_str());
      spec.attribute("symbol").set_value(specName.c_str());
   }

   auto bundles = spec.child("bundles");
   auto parms = spec.child("parameters");
   size_t numParms = 0;
   for(auto parm : parms.children("parameter"))
   {
      numParms = std::max<size_t>(numParms, parm.attribute("index").as_ullong() + 1);
   }
   for(auto& param : params)
   {
      const auto index = std::to_string(getOrigIndex(f0, param.argNo));
      auto parm = parms.find_child_by_attribute("parameter", "index", index.c_str());
      auto bundle = bundles.find_child_by_attribute("bundle", "name", parm.attribute("bundle").as_string());
      if(!parm || !bundle)
      {
         xmlModule.remove_child(spec);
         return fallback();
      }
      param.bundle = parm.attribute("bundle").as_string();
      param.offsetBundle = param.bundle + "_offset";
      std::string arrayDims;
      uint64_t elemCount = 1;
      for(const auto dim : param.dims)
      {
         arrayDims += (arrayDims.empty() ? "" : ",") + std::to_string(dim);
         elemCount *= dim;
      }
      // The parameter now stands for the whole object, an array like any partitioned parameter.
      bundle.attribute("mode").set_value("array");
      const auto setAttr = [&](pugi::xml_node node, const char* name, const std::string& value) {
         auto a = node.attribute(name);
         (a ? a : node.append_attribute(name)).set_value(value.c_str());
      };
      setAttr(parm, "array_dims", arrayDims);
      setAttr(parm, "elem_count", std::to_string(elemCount));
      setAttr(parm, "size_in_bytes", std::to_string(elemCount * param.elemSizeInBytes));
      setAttr(parm, "extent_known", "1");

      const std::string offsetType = param.offsetBits > 32 ? "unsigned long long" : "unsigned int";
      auto offsetBundle = bundles.append_child("bundle");
      offsetBundle.append_attribute("mode").set_value("default");
      offsetBundle.append_attribute("name").set_value(param.offsetBundle.c_str());
      auto offsetParm = parms.append_child("parameter");
      offsetParm.append_attribute("bundle").set_value(param.offsetBundle.c_str());
      offsetParm.append_attribute("extent_known").set_value("0");
      offsetParm.append_attribute("includes").set_value("");
      param.offsetSourceIndex = numParms++;
      offsetParm.append_attribute("index").set_value(static_cast<unsigned long long>(param.offsetSourceIndex));
      offsetParm.append_attribute("original_typename").set_value(offsetType.c_str());
      offsetParm.append_attribute("port").set_value(param.offsetBundle.c_str());
      offsetParm.append_attribute("size_in_bytes").set_value(param.offsetBits / 8);
      offsetParm.append_attribute("source_restrict").set_value("0");
      offsetParm.append_attribute("typename").set_value(offsetType.c_str());
   }
   return true;
}

bool loadXMLModule(pugi::xml_document& doc, const std::string& outdirName)
{
   const auto arch_filename = outdirName + "/architecture.xml";
   if(!doc.load_file(arch_filename.c_str()))
   {
      errs() << "[ARR_PART] architecture.xml cannot be loaded\n";
      return false;
   }
   assert(!doc.empty() && "The architecture.xml file should have at least 1 module");
   assert(doc.next_sibling().empty() &&
          "There should not be another module (FIXME: in future there could be multiple modules?)");
   return true;
}

std::string getDemangled(const std::string& declname)
{
   int status;
   char* demangledOutbuffer = abi::__cxa_demangle(declname.c_str(), nullptr, nullptr, &status);
   if(status == 0)
   {
      std::string res = declname;
      if(std::string(demangledOutbuffer).find_last_of('(') != std::string::npos)
      {
         res = demangledOutbuffer;
         auto parPos = res.find('(');
         assert(parPos != std::string::npos);
         res = res.substr(0, parPos);
      }
      free(demangledOutbuffer);
      return res;
   }

   assert(demangledOutbuffer == nullptr);

   return declname;
}

/**
 * Searches the top function in the Module and set it to the arrPartCtx.topFn.
 * It returns true if it is found, false otherwise.
 */
Function* findTopFunction(Module& M, const std::string& topFunctionNameArgPass)
{
   auto pred = [&](const Function& f) { return getDemangled(f.getName().str()) == topFunctionNameArgPass; };
   size_t numTopFn = std::count_if(M.functions().begin(), M.functions().end(), pred);

   if(numTopFn == 0)
   {
      errs() << "[ARR_PART] The top function specified `" << topFunctionNameArgPass
             << "` does not correspond to any function in the program\n";
      return nullptr;
   }

   if(numTopFn != 1)
   {
      errs() << "[ARR_PART] The top function specified `" << topFunctionNameArgPass
             << "` correspond to 2 or more functions in the program\n";
      return nullptr;
   }

   return &(*std::find_if(M.functions().begin(), M.functions().end(), pred));
}


Value* getUnderlyingObjectCompat(Value* v, const DataLayout& DL)
{
#if LLVM_VERSION_MAJOR >= 12
   (void)DL;
   return getUnderlyingObject(v);
#else
   return GetUnderlyingObject(v, DL);
#endif
}

bool isPartitionedMemory(const Value* base, ArrPartCtx& arrPartCtx, FnPartInfo* fnPartInfo)
{
   if(const auto* globalVar = dyn_cast<GlobalVariable>(base))
   {
      return findPartInfoInContainer(globalVar, arrPartCtx.globalVars) != arrPartCtx.globalVars.end();
   }
   if(fnPartInfo == nullptr)
   {
      return false;
   }
   if(const auto* arg = dyn_cast<Argument>(base))
   {
      return findPartInfoInContainer(arg, fnPartInfo->args) != fnPartInfo->args.end();
   }
   if(const auto* allocaInst = dyn_cast<AllocaInst>(base))
   {
      return findPartInfoInContainer(allocaInst, fnPartInfo->allocs) != fnPartInfo->allocs.end();
   }
   return false;
}

bool isPartitionedMemory(const Value* base, ArrPartCtx& arrPartCtx, const Function& F)
{
   auto it = arrPartCtx.fnTable.find(F.getName());
   return isPartitionedMemory(base, arrPartCtx, it == arrPartCtx.fnTable.end() ? nullptr : &it->second);
}
