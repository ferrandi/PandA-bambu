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
 *   Copyright (C) 2018-2026 Politecnico di Milano
 *
 * Part of the PandA Project, under the Apache License v2.0 with LLVM Exceptions.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 */
/**
 * @file plugin_ASTAnalyzer.cpp
 * @brief Plugin analyzing the Clang AST retrieving useful information for PandA
 *
 * @author Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
 * @author Michele Fiorito <michele.fiorito@polimi.it>
 *
 */
#ifndef NDEBUG
#define NDEBUG
#endif
#include "plugin_includes.hpp"

#include <clang/AST/AST.h>
#include <clang/AST/ASTConsumer.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclFriend.h>
#include <clang/AST/GlobalDecl.h>
#include <clang/AST/Mangle.h>
#include <clang/AST/RecordLayout.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Type.h>
#include <clang/Basic/Builtins.h>
#if PANDA_LLVM_CLANG_MAJOR >= 11
#include <clang/Analysis/CallGraph.h>
#endif
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/FrontendPluginRegistry.h>
#include <clang/Lex/LexDiagnostic.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Lex/Token.h>
#include <clang/Parse/Parser.h>
#if PANDA_LLVM_CLANG_MAJOR >= 17
#include <clang/Sema/EnterExpressionEvaluationContext.h>
#endif
#include <clang/Sema/Scope.h>
#include <clang/Sema/Sema.h>
#include <llvm/Support/raw_ostream.h>

#include <pugixml.hpp>

#include "axi_interface_profile.hpp"
#include "bounded_decimal.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#define REWRITE_REGEX

#define THIS_PARAM_NAME "this"

#if PANDA_LLVM_CLANG_MAJOR > 9
#define make_unique std::make_unique
#else
#define make_unique llvm::make_unique
#endif

using namespace llvm;
using namespace clang;

static inline __attribute__((always_inline)) bool iequals(const char* a, const char* b)
{
   return strcasecmp(a, b) == 0;
}

static inline __attribute__((always_inline)) bool iequals(const std::string& a, const char* b)
{
   return iequals(a.c_str(), b);
}

// static inline __attribute__((always_inline)) bool iequals(const std::string& a, const std::string& b)
// {
//    return iequals(a.c_str(), b.c_str());
// }

static inline __attribute__((always_inline)) std::string to_lower(const std::string& str)
{
   std::string s;
   s.reserve(str.size());
   std::transform(str.begin(), str.end(), std::back_inserter(s), [](unsigned char c) { return std::tolower(c); });
   return s;
}

struct key_loc_t
{
   std::string id;
   SourceLocation loc;

   key_loc_t(const std::string& _id, const SourceLocation& _loc) : id(_id), loc(_loc)
   {
   }
};

struct key_loc_cmp
{
   bool operator()(const key_loc_t& a, const key_loc_t& b) const
   {
      return strcasecmp(a.id.c_str(), b.id.c_str()) < 0;
   }
};
typedef std::map<key_loc_t, std::string, key_loc_cmp> attr_map_t;

pugi::xml_node& operator<<(pugi::xml_node& _n, const attr_map_t& _m)
{
   for(auto& p : _m)
   {
      _n.append_attribute(p.first.id.c_str()).set_value(p.second.c_str());
   }
   return _n;
}

const pugi::xml_node& operator>>(const pugi::xml_node& _n, attr_map_t& _m)
{
   for(auto& attr : _n.attributes())
   {
      _m.emplace(key_loc_t(attr.name(), SourceLocation()), attr.value());
   }
   return _n;
}

static void attr_map_set_union(attr_map_t& a, const attr_map_t& b)
{
   key_loc_cmp comp{};
   auto first1 = a.begin(), last1 = a.end();
   auto first2 = b.begin(), last2 = b.end();
   auto d_first = std::inserter(a, a.end());
   for(; first1 != last1; ++d_first)
   {
      if(first2 == last2)
         return;

      if(comp(first2->first, first1->first))
         *d_first = *first2++;
      else
      {
         *d_first = *first1;
         if(!comp(first1->first, first2->first))
            ++first2;
         ++first1;
      }
   }
   std::copy(first2, last2, d_first);
}

typedef std::map<std::string, attr_map_t> key_attr_map_t;

static void key_attr_map_set_union(std::map<std::string, attr_map_t>& a, const std::map<std::string, attr_map_t>& b)
{
   auto first1 = a.begin(), last1 = a.end();
   auto first2 = b.begin(), last2 = b.end();
   auto d_first = std::inserter(a, a.end());
   for(; first1 != last1; ++d_first)
   {
      if(first2 == last2)
         return;

      if(first2->first < first1->first)
         *d_first = *first2++;
      else
      {
         // *d_first = *first1;
         if(!(first1->first < first2->first))
         {
            attr_map_set_union(first1->second, first2->second);
            ++first2;
         }
         ++first1;
      }
   }
   std::copy(first2, last2, d_first);
}

struct __interface_attr
{
   std::map<std::string, attr_map_t> bundles;
   std::map<std::string, attr_map_t> parameters;

   __interface_attr& operator=(const __interface_attr& other)
   {
      key_attr_map_set_union(bundles, other.bundles);
      key_attr_map_set_union(parameters, other.parameters);
      return *this;
   }
};
typedef __interface_attr interface_attr_t;

pugi::xml_node& operator<<(pugi::xml_node& _n, const interface_attr_t& _m)
{
   auto ifaces = _n.append_child("bundles");
   for(auto& p : _m.bundles)
   {
      auto iface = ifaces.append_child("bundle");
      iface << p.second;
   }
   auto parms = _n.append_child("parameters");
   for(auto& p : _m.parameters)
   {
      auto parm = parms.append_child("parameter");
      parm << p.second;
   }
   return _n;
}

const pugi::xml_node& operator>>(const pugi::xml_node& _n, interface_attr_t& _m)
{
   pugi::xml_node c;
   if((c = _n.child("bundles")))
   {
      for(auto& i : c)
      {
         std::string bundleName = i.attribute("name").value();
         i >> _m.bundles[bundleName];
      }
   }
   if((c = _n.child("parameters")))
   {
      for(auto& p : c)
      {
         std::string parmPort = p.attribute("port").value();
         p >> _m.parameters[parmPort];
      }
   }
   return _n;
}

struct __func_attr
{
   attr_map_t attrs;
   interface_attr_t ifaces;

   __func_attr& operator=(const __func_attr& other)
   {
      attr_map_set_union(attrs, other.attrs);
      ifaces = other.ifaces;
      return *this;
   }
};
typedef __func_attr func_attr_t;

pugi::xml_node& operator<<(pugi::xml_node& _n, const func_attr_t& _m)
{
   return _n << _m.attrs << _m.ifaces;
}

const pugi::xml_node& operator>>(const pugi::xml_node& _n, func_attr_t& _m)
{
   _n >> _m.attrs;
   _n >> _m.ifaces;
   return _n;
}

struct pragma_line_t
{
 public:
   // Preprocessor reference
   Preprocessor* PP;
   // Pragma begin location
   SourceLocation pragmaLoc;
   // Pragma class identifier
   std::string id;
   // Pragma class identifier location
   SourceLocation loc;
   // Pragma attributes
   attr_map_t attrs;
   // Keep every occurrence of the AXI profile attributes. The ordinary
   // attribute map is intentionally keyed by name and therefore only keeps
   // the last spelling of a duplicate; O/D need occurrence-level validation.
   std::vector<std::pair<key_loc_t, std::string>> axi_profile_attrs;
   // Function whose body was being parsed when the pragma was read, if any. The bodies of the member functions defined
   // in a class are parsed after the class: the pragmas inside them have no owner.
   const FunctionDecl* owner = nullptr;
   // Canonical declaration of the function the pragma is written for, once known: see HLSASTConsumer::PragmaTarget
   const FunctionDecl* target = nullptr;

   pragma_line_t(Preprocessor* _PP, const SourceLocation& _pragmaLoc, const std::string& _id,
                 const SourceLocation& _loc)
       : PP(_PP), pragmaLoc(_pragmaLoc), id(_id), loc(_loc)
   {
   }
};

enum ParseAction
{
   ParseAction_None = 0,
   ParseAction_Analyze = 1,
   ParseAction_Optimize = 2,
};

#define DEBUG_TYPE "hls-pragmas"

using reported_diag_t = std::tuple<unsigned, int, std::string>;

/// When set, a diagnostic with the same location, level and message as one already reported is dropped. The pragmas of
/// a function template are analyzed again for each instantiation, and would otherwise report the same problem once per
/// instantiation.
static std::set<reported_diag_t>* ReportedDiagnostics = nullptr;

static void Report(DiagnosticsEngine& D, const SourceLocation& loc, DiagnosticsEngine::Level level, StringRef msg)
{
   if(ReportedDiagnostics &&
      !ReportedDiagnostics->emplace(loc.getRawEncoding(), static_cast<int>(level), msg.str()).second)
   {
      return;
   }
   D.Report(loc, D.getCustomDiagID(level, "%0")).AddString(msg);
}

/// Set by -transform-remarks (bambu passes it at verbosity 4 or higher): remarks about the requests of the HLS pragmas
/// that are accepted but cannot be honored as written.
static bool TransformRemarks = false;

/// A remark of -transform-remarks, once per location and message: the pragmas of a function template are analyzed for
/// each instantiation.
static void TransformRemark(DiagnosticsEngine& D, const SourceLocation& loc, StringRef msg)
{
   static std::set<std::pair<unsigned, std::string>> reported;
   if(TransformRemarks && reported.emplace(loc.getRawEncoding(), msg.str()).second)
   {
      D.Report(loc, D.getCustomDiagID(DiagnosticsEngine::Remark, "%0")).AddString(msg);
   }
}

static void ReportDuplicate(DiagnosticsEngine& D, const SourceLocation& loc, const SourceLocation& prev, StringRef msg)
{
   Report(D, loc, DiagnosticsEngine::Error, "");
   Report(D, prev, DiagnosticsEngine::Remark, "Previously defined here");
}

static std::string MangledName(MangleContext* MC, NamedDecl* D)
{
   if(!MC->shouldMangleDeclName(D))
   {
      return D->getDeclName().getAsString();
   }
   std::string fsym;
   raw_string_ostream ss(fsym);
   if(auto CD = dyn_cast<CXXConstructorDecl>(D))
   {
#if PANDA_LLVM_CLANG_MAJOR > 10
      MC->mangleName(GlobalDecl(CD, CXXCtorType::Ctor_Complete), ss);
#else
      MC->mangleCXXCtor(CD, CXXCtorType::Ctor_Complete, ss);
#endif
   }
   else if(auto CD = dyn_cast<CXXDestructorDecl>(D))
   {
#if PANDA_LLVM_CLANG_MAJOR > 10
      MC->mangleName(GlobalDecl(CD, CXXDtorType::Dtor_Complete), ss);
#else
      MC->mangleCXXDtor(CD, CXXDtorType::Dtor_Complete, ss);
#endif
   }
   else if(MC->shouldMangleCXXName(D))
   {
      MC->mangleCXXName(D, ss);
   }
   else
   {
      MC->mangleName(D, ss);
   }
   ss.flush();
   return fsym;
}

static func_attr_t& GetFuncAttr(std::map<std::string, func_attr_t>& funcAttrs, MangleContext* MC, FunctionDecl* FD)
{
   const auto funcSymbol = MangledName(MC, FD);
   auto funcIt = funcAttrs.find(funcSymbol);
   if(funcIt == funcAttrs.end())
   {
      funcIt = funcAttrs.emplace(funcSymbol, func_attr_t()).first;
      funcIt->second.attrs.emplace(key_loc_t("symbol", FD->getLocation()), funcSymbol);
      funcIt->second.attrs.emplace(key_loc_t("name", FD->getLocation()), FD->getQualifiedNameAsString());
   }
   return funcIt->second;
}

class HLSPragmaParser
{
 public:
   HLSPragmaParser() = default;

   virtual ~HLSPragmaParser() = default;

   /**
    * @brief Check pragma id matching and handle pragma
    * @return bool true on pragma id match, false else
    */
   virtual bool HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                             PragmaIntroducer
#else
                             PragmaIntroducerKind
#endif
                                 Introducer,
                             Token& PragmaTok, Token& Tok)
   {
      return false;
   }
};

class HLSPragmaHandler : public PragmaHandler
{
 public:
   using HLSPragmaParserSet = std::map<std::string, std::shared_ptr<HLSPragmaParser>>;

 private:
   const HLSPragmaParserSet& _parsers;
   std::list<pragma_line_t>& _pragmas;
   CompilerInstance& _CI;

   inline void Report(Preprocessor& PP, const SourceLocation& loc, DiagnosticsEngine::Level level, StringRef msg) const
   {
      ::Report(PP.getDiagnostics(), loc, level, msg);
   }

 public:
   HLSPragmaHandler(StringRef name, const HLSPragmaParserSet& parsers, std::list<pragma_line_t>& pragmas,
                    CompilerInstance& CI)
       : PragmaHandler(name), _parsers(parsers), _pragmas(pragmas), _CI(CI)
   {
   }

   void HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                     PragmaIntroducer
#else
                     PragmaIntroducerKind
#endif
                         Introducer,
                     Token& pragmaTok) override
   {
      auto pragmaLoc = pragmaTok.getLocation();
      Token Tok{};

      PP.Lex(Tok);
      const auto pragma_class = to_lower(PP.getSpelling(Tok));
      const auto parser_it = _parsers.find(pragma_class);
      if(parser_it != _parsers.end())
      {
         if(parser_it->second->HandlePragma(PP, Introducer, pragmaTok, Tok))
         {
            return;
         }
         pragma_line_t p(&PP, pragmaLoc, pragma_class, Tok.getLocation());
         if(_CI.hasSema())
         {
            p.owner = _CI.getSema().getCurFunctionDecl();
         }
         for(PP.Lex(Tok); Tok.isNot(tok::eod);)
         {
            if(Tok.isOneOf(tok::identifier, tok::raw_identifier, tok::kw_register))
            {
               auto& attr_val = p.attrs[key_loc_t(PP.getSpelling(Tok), Tok.getLocation())];
               attr_val = "";
               const auto attr_id = to_lower(PP.getSpelling(Tok));
               const auto is_axi_profile_attr = attr_id == "num_read_outstanding" ||
                                                attr_id == "num_write_outstanding" || attr_id == "read_fifo_depth" ||
                                                attr_id == "write_burst_outstanding" || attr_id == "write_fifo_depth" ||
                                                attr_id == "latency";
               const auto attr_loc = Tok.getLocation();

               PP.Lex(Tok);
               if(Tok.is(tok::equal))
               {
                  PP.Lex(Tok);
                  if(Tok.isOneOf(tok::identifier, tok::raw_identifier, tok::kw_true, tok::kw_false) ||
                     tok::isLiteral(Tok.getKind()))
                  {
                     attr_val = PP.getSpelling(Tok);
                     PP.Lex(Tok);
                     while(Tok.is(tok::comma))
                     {
                        PP.Lex(Tok);
                        if(Tok.isOneOf(tok::identifier, tok::raw_identifier, tok::kw_true, tok::kw_false) ||
                           tok::isLiteral(Tok.getKind()))
                        {
                           attr_val += "," + PP.getSpelling(Tok);
                           PP.Lex(Tok);
                        }
                        else
                        {
                           return Report(PP, Tok.getLocation(), DiagnosticsEngine::Error, "Unexpected token");
                        }
                     }
                     if(is_axi_profile_attr)
                     {
                        p.axi_profile_attrs.emplace_back(key_loc_t(attr_id, attr_loc), attr_val);
                     }
                     continue;
                  }
               }
               else if(Tok.isOneOf(tok::identifier, tok::raw_identifier, tok::eod))
               {
                  if(is_axi_profile_attr)
                  {
                     p.axi_profile_attrs.emplace_back(key_loc_t(attr_id, attr_loc), attr_val);
                  }
                  continue;
               }
            }
            return Report(PP, Tok.getLocation(), DiagnosticsEngine::Error, "Unexpected token");
         }
         LLVM_DEBUG(dbgs() << "Parsed pragma " << p.id << " (" << p.attrs.size() << ") "
                           << p.loc.printToString(PP.getSourceManager()) << "\n");
         _pragmas.push_back(std::move(p));
         return;
      }
      Report(PP, Tok.getLocation(), DiagnosticsEngine::Warning, "Unknown HLS pragma");
   }
};

class HLSPragmaAnalyzer
{
   DiagnosticsEngine& _D;
   MangleContext* _MC;

 protected:
   PrintingPolicy _PP;
   std::map<std::string, func_attr_t>& _func_attributes;

   inline void Report(const SourceLocation& loc, DiagnosticsEngine::Level level, StringRef msg) const
   {
      ::Report(_D, loc, level, msg);
   }

   inline void ReportError(const SourceLocation& loc, StringRef msg) const
   {
      ::Report(_D, loc, DiagnosticsEngine::Level::Error, msg);
   }

   inline void ReportDuplicate(const SourceLocation& loc, const SourceLocation& prev, StringRef msg) const
   {
      ::ReportDuplicate(_D, loc, prev, msg);
   }

   inline std::string MangledName(NamedDecl* FD) const
   {
      return ::MangledName(_MC, FD);
   }

   inline void ForwardAttr(func_attr_t& func_attr, attr_map_t::const_reference attr, const std::string& prefix) const
   {
      func_attr.attrs.emplace(key_loc_t(to_lower(prefix + attr.first.id), attr.first.loc), attr.second);
   }

   inline func_attr_t& GetFuncAttr(FunctionDecl* FD)
   {
      return ::GetFuncAttr(_func_attributes, _MC, FD);
   }

 public:
   HLSPragmaAnalyzer(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : _D(ctx.getDiagnostics()), _MC(ctx.createMangleContext()), _PP(pp), _func_attributes(func_attributes)
   {
   }

   virtual ~HLSPragmaAnalyzer()
   {
      delete _MC;
   };

   /**
    * @brief Analyze pragma associated with given function declaration
    *
    * @param FD Function declaration
    * @param p Parsed pragma line
    */
   virtual void operator()(FunctionDecl* FD, const pragma_line_t& p)
   {
   }

   /**
    * @brief Return true if the analyzer can handle a pragma associated with a dependent function template pattern.
    */
   virtual bool allowDependentFunctionDecl() const
   {
      return false;
   }

   /**
    * @brief Return true if the pragma needs the body of the function: a declaration without a body leaves it pending
    * for the definition of the same function.
    */
   virtual bool requiresDefinition() const
   {
      return false;
   }

   /**
    * @brief Called for each function declaration after all associated pragmas have been analyzed
    *
    * @param FD Function declaration
    */
   virtual void finalize(FunctionDecl* FD)
   {
   }
};

/// True when the attributes of a loop already carry an unroll request: '#pragma clang loop unroll(...)',
/// '#pragma unroll'/'#pragma nounroll' or '#pragma HLS unroll', with or without a factor.
static bool HasUnrollHint(ArrayRef<const Attr*> attrs)
{
   for(const auto* attr : attrs)
   {
      if(const auto* hint = dyn_cast<LoopHintAttr>(attr))
      {
         if(hint->getOption() == LoopHintAttr::Unroll || hint->getOption() == LoopHintAttr::UnrollCount)
         {
            return true;
         }
      }
   }
   return false;
}

/// The unroll request among the attributes of a loop that keeps it a loop: a factor or a request not to unroll.
static const LoopHintAttr* PartialUnrollHint(ArrayRef<const Attr*> attrs)
{
   for(const auto* attr : attrs)
   {
      if(const auto* hint = dyn_cast<LoopHintAttr>(attr))
      {
         if(hint->getOption() == LoopHintAttr::UnrollCount ||
            (hint->getOption() == LoopHintAttr::Unroll && hint->getState() == LoopHintAttr::Disable))
         {
            return hint;
         }
      }
   }
   return nullptr;
}

/// The value of E when it is an integer constant expression.
static bool EvaluateInteger(const Expr* E, const ASTContext& ctx, int64_t& value)
{
   if(!E || E->isValueDependent() || E->isTypeDependent())
   {
      return false;
   }
#if PANDA_LLVM_CLANG_MAJOR >= 8
   Expr::EvalResult result;
   if(!E->EvaluateAsInt(result, ctx) || !result.Val.getInt().isSignedIntN(64))
   {
      return false;
   }
   value = result.Val.getInt().getExtValue();
#else
   llvm::APSInt result;
   if(!E->EvaluateAsInt(result, ctx) || !result.isSignedIntN(64))
   {
      return false;
   }
   value = result.getExtValue();
#endif
   return true;
}

/// The trip count of a for loop of the usual form, for(i = a; i < b; i++) or i <= b, i != b, i += s with constants,
/// or -1 when it is not known from the source.
static int64_t ConstantTripCount(const Stmt* loop, const ASTContext& ctx)
{
   const auto* FS = dyn_cast<ForStmt>(loop);
   if(!FS || !FS->getInit() || !FS->getCond() || !FS->getInc())
   {
      return -1;
   }
   const VarDecl* var = nullptr;
   int64_t start = 0;
   if(const auto* DS = dyn_cast<DeclStmt>(FS->getInit()))
   {
      var = DS->isSingleDecl() ? dyn_cast<VarDecl>(DS->getSingleDecl()) : nullptr;
      if(!var || !EvaluateInteger(var->getInit(), ctx, start))
      {
         return -1;
      }
   }
   else
   {
      const auto* BO = dyn_cast<clang::BinaryOperator>(FS->getInit());
      const auto* DRE =
          BO && BO->getOpcode() == BO_Assign ? dyn_cast<DeclRefExpr>(BO->getLHS()->IgnoreParenImpCasts()) : nullptr;
      var = DRE ? dyn_cast<VarDecl>(DRE->getDecl()) : nullptr;
      if(!var || !EvaluateInteger(BO->getRHS(), ctx, start))
      {
         return -1;
      }
   }
   const auto isVar = [&](const Expr* E) {
      const auto* DRE = dyn_cast<DeclRefExpr>(E->IgnoreParenImpCasts());
      return var && DRE && DRE->getDecl() == var;
   };
   const auto* cond = dyn_cast<clang::BinaryOperator>(FS->getCond()->IgnoreParenImpCasts());
   if(!cond)
   {
      return -1;
   }
   auto op = cond->getOpcode();
   int64_t end = 0;
   if(!(isVar(cond->getLHS()) && EvaluateInteger(cond->getRHS(), ctx, end)))
   {
      if(!(isVar(cond->getRHS()) && EvaluateInteger(cond->getLHS(), ctx, end)))
      {
         return -1;
      }
      // b > i is i < b.
      op = op == BO_GT ? BO_LT : op == BO_GE ? BO_LE : op;
   }
   int64_t step = 0;
   const auto* inc = FS->getInc()->IgnoreParenImpCasts();
   const auto* UO = dyn_cast<clang::UnaryOperator>(inc);
   const auto* CA = dyn_cast<clang::CompoundAssignOperator>(inc);
   if(UO && UO->isIncrementOp() && isVar(UO->getSubExpr()))
   {
      step = 1;
   }
   else if(!(CA && CA->getOpcode() == BO_AddAssign && isVar(CA->getLHS()) && EvaluateInteger(CA->getRHS(), ctx, step)))
   {
      return -1;
   }
   if(step <= 0)
   {
      return -1;
   }
   if(op == BO_LT)
   {
      return end > start ? (end - start + step - 1) / step : 0;
   }
   if(op == BO_LE)
   {
      return end >= start ? (end - start) / step + 1 : 0;
   }
   if(op == BO_NE && step == 1)
   {
      return end >= start ? end - start : -1;
   }
   return -1;
}

static bool IsLoop(const Stmt* S)
{
   return isa<ForStmt>(S) || isa<WhileStmt>(S) || isa<DoStmt>(S) || isa<CXXForRangeStmt>(S);
}

static LoopHintAttr* CreateFullUnrollHint(ASTContext& ctx)
{
#if PANDA_LLVM_CLANG_MAJOR >= 10
   return LoopHintAttr::CreateImplicit(ctx, LoopHintAttr::Unroll, LoopHintAttr::Full, nullptr);
#else
   return LoopHintAttr::CreateImplicit(ctx, LoopHintAttr::Pragma_clang_loop, LoopHintAttr::Unroll, LoopHintAttr::Full,
                                       nullptr);
#endif
}

/// Gives every loop below the statement held in slot, nested loops included, the hint that
/// '#pragma clang loop unroll(full)' produces, unless the loop already carries an unroll request: that one is the
/// user's choice and is kept. The loop is wrapped in an AttributedStmt that replaces it in its parent, so CodeGen
/// emits llvm.loop.unroll.full and the LLVM unroller replicates the loop when its trip count is a compile-time
/// constant. Lambdas and blocks are separate functions and are not entered. inLoop tells a request coming from a
/// pipelined loop (its nested loops are unrolled) from one coming from a pipelined function (all its loops are).
static void RequestFullUnroll(ASTContext& ctx, Stmt*& slot, const FunctionDecl* FD, bool inLoop = false)
{
   auto* S = slot;
   if(!S || isa<LambdaExpr>(S) || isa<BlockExpr>(S))
   {
      return;
   }
   auto* AS = dyn_cast<AttributedStmt>(S);
   auto* loop = AS ? AS->getSubStmt() : S;
   if(!IsLoop(loop))
   {
      for(auto& child : S->children())
      {
         RequestFullUnroll(ctx, child, FD, inLoop);
      }
      return;
   }
   // The nested loops first: the loop statement itself stays in place, only its parent slot changes.
   for(auto& child : loop->children())
   {
      RequestFullUnroll(ctx, child, FD, inLoop);
   }
   if(AS)
   {
      const auto* hint = PartialUnrollHint(AS->getAttrs());
      int64_t factor = 0;
      const auto trip = hint ? ConstantTripCount(loop, ctx) : -1;
      // A factor at least as large as a trip count known from the source unrolls the loop fully: no remark.
      const auto unrolled_fully = hint && hint->getOption() == LoopHintAttr::UnrollCount &&
                                  EvaluateInteger(hint->getValue(), ctx, factor) && trip >= 0 && factor >= trip;
      if(hint && !unrolled_fully)
      {
         // Before clang 11 the attributes of a pragma have no location of their own: the loop has.
         auto loc = hint->getLocation();
         if(loc.isInvalid())
         {
            loc = AS->getAttrLoc();
         }
         if(loc.isInvalid())
         {
#if PANDA_LLVM_CLANG_MAJOR >= 7
            loc = loop->getBeginLoc();
#else
            loc = loop->getLocStart();
#endif
         }
         const auto request = hint->getOption() != LoopHintAttr::UnrollCount ? std::string("no unrolling") :
                              factor > 0                                     ? "a factor of " + std::to_string(factor) :
                                                                               std::string("a factor");
         // A loop is kept for sure only when the trip count is known and the factor does not reach it.
         const auto keeps = hint->getOption() != LoopHintAttr::UnrollCount || (trip >= 0 && factor > 0);
         if(inLoop)
         {
            TransformRemark(ctx.getDiagnostics(), loc,
                            "loop-pipeline: this loop keeps its own unroll request (" + request +
                                "), while the pipelining of the loop that contains it unrolls all its other nested "
                                "loops fully; that loop " +
                                (keeps ? "keeps" : "may keep") +
                                " a nested loop, and pipelining a loop that still has a nested loop is an error: "
                                "remove the request or unroll it fully");
         }
         else
         {
            TransformRemark(ctx.getDiagnostics(), loc,
                            "function-pipeline: this loop keeps its own unroll request (" + request +
                                "), while the pipelining of '" + FD->getNameAsString() +
                                "' unrolls all its other loops fully; the function " + (keeps ? "keeps" : "may keep") +
                                " a loop, and a function that still has a loop is not pipelined: remove the request "
                                "or unroll it fully");
         }
      }
      if(!HasUnrollHint(AS->getAttrs()))
      {
         SmallVector<const Attr*, 4> attrs(AS->getAttrs().begin(), AS->getAttrs().end());
         attrs.push_back(CreateFullUnrollHint(ctx));
         slot = AttributedStmt::Create(ctx, AS->getAttrLoc(), attrs, loop);
      }
      return;
   }
   const Attr* attrs[] = {CreateFullUnrollHint(ctx)};
   slot = AttributedStmt::Create(ctx,
#if PANDA_LLVM_CLANG_MAJOR >= 7
                                 S->getBeginLoc(),
#else
                                 S->getLocStart(),
#endif
                                 attrs, S);
}

/// Annotation string of the loop form of #pragma HLS pipeline II=<expression>: the expression is evaluated for each
/// function (each instantiation of a template), and the string is then replaced by "pipeline;II=" followed by the
/// value on 10 digits, so that the string keeps its length and its type.
static constexpr const char* LoopPipelineIIExpression = "pipeline;II=expression";
/// Annotation string of the function form of #pragma HLS pipeline II=<expression>
static constexpr const char* FunctionPipelineIIExpression = "function pipeline;II=expression";

/// The string literal argument of a call to __builtin_annotation, null for any other expression
static const clang::StringLiteral* AnnotationString(const Expr* E)
{
   const auto* call = dyn_cast_or_null<CallExpr>(E ? E->IgnoreParenImpCasts() : nullptr);
   const auto* callee = call ? call->getDirectCallee() : nullptr;
   if(!callee || !callee->getIdentifier() || callee->getName() != "__builtin_annotation" || call->getNumArgs() < 2)
   {
      return nullptr;
   }
   return dyn_cast<clang::StringLiteral>(call->getArg(1)->IgnoreParenImpCasts());
}

/// True when S is the statement injected by the loop form of #pragma HLS pipeline:
/// if(__builtin_annotation(0, "pipeline;II=N")) {} [else]
static bool IsLoopPipelineAnnotation(const Stmt* S)
{
   const auto* IS = dyn_cast_or_null<IfStmt>(S);
   const auto* str = IS ? AnnotationString(IS->getCond()) : nullptr;
   if(!str)
   {
      return false;
   }
   const auto text = str->getString();
   return text == "pipeline" || text.substr(0, 9) == "pipeline;";
}

/// The expression written after II= in #pragma HLS pipeline II=<expression>, which the pragma handler injects as the
/// first argument of the annotation: __builtin_annotation(0 * sizeof(((void)(<expression>), 0)), "...").
/// The expression is an unevaluated operand of any type, so that it generates no code and the checks are done here.
static const Expr* PipelineIIExpression(const CallExpr* call)
{
   const auto* mul = dyn_cast<clang::BinaryOperator>(call->getArg(0)->IgnoreParenImpCasts());
   const auto* size = mul && mul->getOpcode() == BO_Mul ?
                          dyn_cast<UnaryExprOrTypeTraitExpr>(mul->getRHS()->IgnoreParenImpCasts()) :
                          nullptr;
   const auto* comma = size && size->getKind() == UETT_SizeOf && !size->isArgumentType() ?
                           dyn_cast<clang::BinaryOperator>(size->getArgumentExpr()->IgnoreParens()) :
                           nullptr;
   const auto* toVoid =
       comma && comma->getOpcode() == BO_Comma ? dyn_cast<CStyleCastExpr>(comma->getLHS()->IgnoreParens()) : nullptr;
   return toVoid ? toVoid->getSubExpr()->IgnoreParens() : nullptr;
}

enum class PipelineIIValue
{
   Known,
   /// depends on template parameters: known only in an instantiation
   Dependent,
   /// an error has been reported
   Invalid
};

/// Evaluates E as a constant expression, false when its value is not known or not well defined. The evaluator goes on
/// after a shift by a negative count or by too many bits and, up to clang 16, only leaves a note: every note is an
/// error.
static bool EvaluateWellDefined(const Expr* E, const ASTContext& ctx, Expr::EvalResult& result)
{
   llvm::SmallVector<PartialDiagnosticAt, 4> notes;
   result.Diag = &notes;
   const auto known = E->isGLValue() && !E->getType()->isIntegralOrEnumerationType() ?
                          E->EvaluateAsLValue(result, ctx) :
                          E->EvaluateAsRValue(result, ctx
#if PANDA_LLVM_CLANG_MAJOR >= 9
                                              ,
                                              /*InConstantContext=*/true
#endif
                          );
   result.Diag = nullptr;
   return known && !result.HasSideEffects && !result.HasUndefinedBehavior && notes.empty();
}

/// Prepares the evaluation of an expression and of the initializers of the const variables that it names. As long as it
/// lives, these variables are constexpr if their initializers are well defined, and have no value otherwise:
/// - the read of a const variable that is not constexpr is accepted (see EvaluateConstant), but it leaves a note, and
///   clang keeps only the first note: the one of a shift would be lost;
/// - in C, and in C++98 up to clang 11, clang reads a variable whose initializer is not well defined without any note.
class ConstantVariables
{
   struct saved_t
   {
      VarDecl* var;
      bool isConstexpr;
      /// null for a declaration that is not the one with the initializer
      EvaluatedStmt* evaluated;
#if PANDA_LLVM_CLANG_MAJOR >= 12
      bool hasConstantInitialization;
#else
      bool checkedICE;
      bool isICE;
#endif
      /// false when the value of the variable is hidden, and kept here
      bool isWellDefined;
      bool wasEvaluated;
      APValue value;
   };
   Sema& _sema;
   const ASTContext& _ctx;
   std::vector<saved_t> _saved;
   std::set<const VarDecl*> _seen;
   bool _isDependent = false;
   bool _isWellDefined = true;

   void Save(const VarDecl* var, EvaluatedStmt* evaluated, bool isWellDefined)
   {
      saved_t saved{};
      saved.isWellDefined = isWellDefined;
      saved.var = const_cast<VarDecl*>(var);
      saved.isConstexpr = var->isConstexpr();
      saved.evaluated = evaluated;
      if(evaluated)
      {
#if PANDA_LLVM_CLANG_MAJOR >= 12
         saved.hasConstantInitialization = evaluated->HasConstantInitialization;
#else
         saved.checkedICE = evaluated->CheckedICE;
         saved.isICE = evaluated->IsICE;
#endif
         saved.wasEvaluated = evaluated->WasEvaluated;
      }
      _saved.push_back(saved);
   }

   void MarkVariable(const VarDecl* var)
   {
      const VarDecl* definition = nullptr;
      const auto* init = var->getAnyInitializer(definition);
      const bool isConst = var->getType().getNonReferenceType().isConstQualified();
      if(!init && isConst && var->getTemplateInstantiationPattern())
      {
         // clang instantiates the initializer of a static member of a class template, or of a variable template, only
         // when the program uses its value
         _sema.InstantiateVariableDefinition(var->getLocation(), const_cast<VarDecl*>(var));
         init = var->getAnyInitializer(definition);
      }
      if(!init)
      {
         return;
      }
      if(init->isValueDependent())
      {
         _isDependent = true;
         return;
      }
      if(var->isConstexpr() || !isConst)
      {
         return;
      }
      Mark(init);
      Expr::EvalResult result;
      const bool isWellDefined = EvaluateWellDefined(init, _ctx, result);
      auto* evaluated = definition->ensureEvaluatedStmt();
      Save(definition, evaluated, isWellDefined);
      if(isWellDefined)
      {
         // Whether the language lets a constant expression read the variable: computed once by clang
#if PANDA_LLVM_CLANG_MAJOR >= 12
         evaluated->HasConstantInitialization = true;
#else
         evaluated->CheckedICE = true;
         evaluated->IsICE = true;
#endif
         _saved.back().var->setConstexpr(true);
         // The evaluator looks at the declaration that the expression names, too
         if(var != definition)
         {
            Save(var, nullptr, true);
            _saved.back().var->setConstexpr(true);
         }
      }
      else
      {
         // An evaluated variable without a value is not a constant
         std::swap(_saved.back().value, evaluated->Evaluated);
         evaluated->WasEvaluated = true;
      }
   }

   void Mark(const Stmt* S)
   {
      if(!S)
      {
         return;
      }
      const auto* ref = dyn_cast<DeclRefExpr>(S);
      const auto* member = dyn_cast<MemberExpr>(S);
      const auto* var = dyn_cast_or_null<VarDecl>(ref ? ref->getDecl() : member ? member->getMemberDecl() : nullptr);
      if(var && _seen.insert(var).second)
      {
         MarkVariable(var);
      }
      for(const auto* child : S->children())
      {
         Mark(child);
      }
      // Up to clang 16 the evaluator drops the notes of __builtin_constant_p(...) ? a : b
      const auto* conditional = dyn_cast<ConditionalOperator>(S);
      const auto* test = conditional ? dyn_cast<CallExpr>(conditional->getCond()->IgnoreParenCasts()) : nullptr;
      if(test && test->getBuiltinCallee() == Builtin::BI__builtin_constant_p && !conditional->isValueDependent())
      {
         Expr::EvalResult condition;
         Expr::EvalResult result;
         _isWellDefined = _isWellDefined && EvaluateWellDefined(conditional->getCond(), _ctx, condition) &&
                          condition.Val.isInt() &&
                          EvaluateWellDefined(condition.Val.getInt().getBoolValue() ? conditional->getTrueExpr() :
                                                                                      conditional->getFalseExpr(),
                                              _ctx, result);
      }
   }

 public:
   ConstantVariables(const Expr* E, Sema& sema) : _sema(sema), _ctx(sema.getASTContext())
   {
      Mark(E);
   }
   ConstantVariables(const ConstantVariables&) = delete;
   ConstantVariables& operator=(const ConstantVariables&) = delete;
   ~ConstantVariables()
   {
      while(!_saved.empty())
      {
         auto& saved = _saved.back();
         saved.var->setConstexpr(saved.isConstexpr);
         if(auto* evaluated = saved.evaluated)
         {
#if PANDA_LLVM_CLANG_MAJOR >= 12
            evaluated->HasConstantInitialization = saved.hasConstantInitialization;
#else
            evaluated->CheckedICE = saved.checkedICE;
            evaluated->IsICE = saved.isICE;
#endif
            if(!saved.isWellDefined)
            {
               std::swap(saved.value, evaluated->Evaluated);
               evaluated->WasEvaluated = saved.wasEvaluated;
            }
         }
         _saved.pop_back();
      }
   }

   /// True when the initializer of a variable depends on template parameters: the expression is in the pattern of a
   /// generic lambda. Clang does not say that a member of a const object depends on them.
   bool isDependent() const
   {
      return _isDependent;
   }

   /// False when the expression contains undefined behavior that the evaluator does not report
   bool isWellDefined() const
   {
      return _isWellDefined;
   }
};

/// Value of an expression of integer or enumeration type that is known at compile time. Unlike EvaluateInteger, it
/// evaluates the expression as a constant one, so that std::is_constant_evaluated() is true, and the value keeps its
/// width and sign. The rules of the language for a constant expression are not required: a const int variable in C and
/// a member of a const object in C++ are accepted, as long as their evaluation is well defined.
static PipelineIIValue EvaluateConstant(const Expr* E, Sema& sema, llvm::APSInt& value)
{
   if(!E->getType()->isIntegralOrEnumerationType())
   {
      return PipelineIIValue::Invalid;
   }
   const ConstantVariables constants(E, sema);
   if(constants.isDependent())
   {
      return PipelineIIValue::Dependent;
   }
   Expr::EvalResult result;
   if(!constants.isWellDefined() || !EvaluateWellDefined(E, sema.getASTContext(), result) || !result.Val.isInt())
   {
      return PipelineIIValue::Invalid;
   }
   value = result.Val.getInt();
   return PipelineIIValue::Known;
}

/// Value of II=<expression> in the annotation call of #pragma HLS pipeline, in [minII, 4294967295]. D is the function
/// or the variable whose definition contains the call.
static PipelineIIValue EvaluatePipelineII(CompilerInstance& CI, const CallExpr* call, const NamedDecl* D,
                                          std::uint32_t minII, std::uint32_t& II)
{
   const auto* FD = dyn_cast<FunctionDecl>(D);
   const auto* VD = dyn_cast<VarDecl>(D);
   auto& diags = CI.getDiagnostics();
   const auto* E = PipelineIIExpression(call);
   if(!E)
   {
      Report(diags, call->getExprLoc(), DiagnosticsEngine::Error, "#pragma HLS pipeline: malformed II expression");
      return PipelineIIValue::Invalid;
   }
   if((FD && FD->isDependentContext()) || E->isValueDependent() || E->isTypeDependent() ||
      E->isInstantiationDependent())
   {
      return PipelineIIValue::Dependent;
   }
   const auto loc =
#if PANDA_LLVM_CLANG_MAJOR >= 7
       E->getBeginLoc();
#else
       E->getLocStart();
#endif
   // The instantiation that gives the value, for an expression that depends on template parameters
   std::string where;
   if((FD && FD->getTemplateInstantiationPattern()) || (VD && VD->getTemplateInstantiationPattern()))
   {
      raw_string_ostream os(where);
      os << " in '";
      D->getNameForDiagnostic(os, D->getASTContext().getPrintingPolicy(), true);
      os << "'";
      os.flush();
   }
   // clang does not instantiate the constexpr templates that an unevaluated operand names: without their definitions
   // the expression would not be a constant
   auto& sema = CI.getSema();
   {
      // As in a constant expression of D: a consteval function may be named only there
      Sema::ContextRAII context(sema, FD ? static_cast<DeclContext*>(const_cast<FunctionDecl*>(FD)) :
                                           const_cast<DeclContext*>(D->getDeclContext()));
      EnterExpressionEvaluationContext constant(sema, Sema::ExpressionEvaluationContext::ConstantEvaluated);
      sema.MarkDeclarationsReferencedInExpr(const_cast<Expr*>(E), /*SkipLocalVariables=*/true);
   }
   // II=2,3 is a mistake, not a comma operator whose value is 3
   const auto* binary = dyn_cast<clang::BinaryOperator>(E);
   const bool isComma = binary && binary->getOpcode() == BO_Comma;
   llvm::APSInt value;
   const auto known = isComma ? PipelineIIValue::Invalid : EvaluateConstant(E, sema, value);
   if(known == PipelineIIValue::Dependent)
   {
      return known;
   }
   if(known == PipelineIIValue::Invalid)
   {
      Report(diags, loc, DiagnosticsEngine::Error,
             "#pragma HLS pipeline: II must be an integer constant expression" + where);
      return PipelineIIValue::Invalid;
   }
   // The value may have any width and sign, 0xffffffffffffffffULL included
   if((value.isSigned() && value.isNegative()) || value.getActiveBits() > 32 || value.getZExtValue() < minII)
   {
      llvm::SmallString<40> text;
      value.toString(text);
      Report(diags, loc, DiagnosticsEngine::Error,
             "#pragma HLS pipeline: II = " + std::string(text.begin(), text.end()) + where + " is out of range [" +
                 std::to_string(minII) + "," + std::to_string(std::numeric_limits<std::uint32_t>::max()) + "]");
      return PipelineIIValue::Invalid;
   }
   II = static_cast<std::uint32_t>(value.getZExtValue());
   return PipelineIIValue::Known;
}

/// Appends to calls the annotation calls of #pragma HLS pipeline II=<expression> below S whose annotation string is
/// marker
static void CollectPipelineIIAnnotations(const Stmt* S, StringRef marker, llvm::SmallVectorImpl<const CallExpr*>& calls)
{
   if(!S)
   {
      return;
   }
   if(const auto* E = dyn_cast<Expr>(S))
   {
      const auto* str = AnnotationString(E);
      if(str && str->getString() == marker)
      {
         calls.push_back(cast<CallExpr>(E->IgnoreParenImpCasts()));
         return;
      }
   }
   // The carrier of the function form is the condition of a static_assert
   if(const auto* DS = dyn_cast<DeclStmt>(S))
   {
      for(const auto* D : DS->decls())
      {
         if(const auto* assertion = dyn_cast<StaticAssertDecl>(D))
         {
            CollectPipelineIIAnnotations(assertion->getAssertExpr(), marker, calls);
         }
      }
   }
   // The children of the body of an OpenMP region are only its captures
   if(const auto* captured = dyn_cast<CapturedStmt>(S))
   {
      CollectPipelineIIAnnotations(captured->getCapturedStmt(), marker, calls);
      return;
   }
   for(const auto* child : S->children())
   {
      CollectPipelineIIAnnotations(child, marker, calls);
   }
}

/// Evaluates II=<expression> in every loop form of #pragma HLS pipeline in S, the body of the function D or an
/// expression of the function or variable D, which is not a template pattern, and replaces the annotation string with
/// "pipeline;II=" and the value on 10 digits. The other annotations are left as they are: an expression that is not
/// valid is reported here (the error stops the compilation), and one that is still dependent belongs to a generic
/// lambda, whose instantiations are resolved on their own. The expression is a dependent argument of the call in a
/// template, so each instantiation has a call of its own: only a call whose arguments are not dependent may be shared
/// with the template, and then its value is the same.
static void ResolvePipelineIIExpressions(CompilerInstance& CI, const Stmt* S, const NamedDecl* D)
{
   llvm::SmallVector<const CallExpr*, 4> calls;
   CollectPipelineIIAnnotations(S, LoopPipelineIIExpression, calls);
   for(const auto* found : calls)
   {
      std::uint32_t II = 0;
      if(EvaluatePipelineII(CI, found, D, 0, II) != PipelineIIValue::Known)
      {
         continue;
      }
      auto* call = const_cast<CallExpr*>(found);
      const auto* str = AnnotationString(call);
      const auto digits = std::to_string(II);
      const auto text = "pipeline;II=" + std::string(10 - digits.size(), '0') + digits;
      auto* replacement = clang::StringLiteral::Create(D->getASTContext(), text, str->getKind(), str->isPascal(),
                                                       str->getType(), str->getStrTokenLoc(0));
      auto* arg = call->getArg(1);
      if(isa<clang::StringLiteral>(arg))
      {
         call->setArg(1, replacement);
      }
      else if(auto* decay = dyn_cast<CastExpr>(arg))
      {
         decay->setSubExpr(replacement);
      }
   }
}

/// Same as above, for all the code of a function: its body and the lambdas in the initializers of a constructor and in
/// the default arguments, which are not in the body of any function.
static void ResolvePipelineIIExpressions(CompilerInstance& CI, const FunctionDecl* FD)
{
   for(const auto* parameter : FD->parameters())
   {
      if(parameter->hasDefaultArg() && !parameter->hasUnparsedDefaultArg() && !parameter->hasUninstantiatedDefaultArg())
      {
         ResolvePipelineIIExpressions(CI, parameter->getDefaultArg(), FD);
      }
   }
   const FunctionDecl* definition = nullptr;
   if(!FD->hasBody(definition))
   {
      return;
   }
   if(const auto* constructor = dyn_cast<CXXConstructorDecl>(definition))
   {
      for(const auto* initializer : constructor->inits())
      {
         ResolvePipelineIIExpressions(CI, initializer->getInit(), FD);
      }
   }
   ResolvePipelineIIExpressions(CI, definition->getBody(), FD);
}

/// Same as above, for the lambdas in the initializer of a variable that is not local to a function
static void ResolvePipelineIIExpressions(CompilerInstance& CI, const VarDecl* VD)
{
   if(VD->hasInit() && !VD->getDeclContext()->isDependentContext() && !VD->getDescribedVarTemplate() &&
      !isa<VarTemplatePartialSpecializationDecl>(VD))
   {
      ResolvePipelineIIExpressions(CI, VD->getInit(), VD);
   }
}

/// Body of a loop statement, null for any other statement
static const Stmt* LoopBody(const Stmt* loop)
{
   if(const auto* F = dyn_cast<ForStmt>(loop))
   {
      return F->getBody();
   }
   if(const auto* W = dyn_cast<WhileStmt>(loop))
   {
      return W->getBody();
   }
   if(const auto* D = dyn_cast<DoStmt>(loop))
   {
      return D->getBody();
   }
   if(const auto* R = dyn_cast<CXXForRangeStmt>(loop))
   {
      return R->getBody();
   }
   return nullptr;
}

/// A pipelined loop is scheduled as one block that starts an iteration every II cycles, so the loops nested in it are
/// fully unrolled: every loop below a loop whose body holds the loop form of #pragma HLS pipeline gets the hint of
/// '#pragma clang loop unroll(full)', unless it carries an unroll request of its own (RequestFullUnroll). This is
/// done on the AST because -fno-unroll-loops marks every loop without an unroll pragma with llvm.loop.unroll.disable,
/// and in the IR that mark cannot be told from a user's '#pragma clang loop unroll(disable)'. A nested loop that is not
/// unrolled (variable trip count, unroll request of its own) makes the scheduler reject the loop pipelining request.
static void UnrollLoopsNestedInPipelinedLoops(ASTContext& ctx, Stmt* S, const FunctionDecl* FD)
{
   if(!S || isa<LambdaExpr>(S) || isa<BlockExpr>(S))
   {
      return;
   }
   auto* AS = dyn_cast<AttributedStmt>(S);
   auto* loop = AS ? AS->getSubStmt() : S;
   if(const auto* body = IsLoop(loop) ? LoopBody(loop) : nullptr)
   {
      bool pipelined = IsLoopPipelineAnnotation(body);
      if(const auto* CS = dyn_cast<CompoundStmt>(body))
      {
         for(const auto* child : CS->body())
         {
            pipelined = pipelined || IsLoopPipelineAnnotation(child);
         }
      }
      if(pipelined)
      {
         for(auto& child : loop->children())
         {
            RequestFullUnroll(ctx, child, FD, true);
         }
      }
   }
   for(auto* child : loop->children())
   {
      UnrollLoopsNestedInPipelinedLoops(ctx, child, FD);
   }
}

/**
 * @brief #pragma HLS pipeline [II=N] ...: function pipelining at function scope, loop pipelining inside a loop body.
 *
 * The loop form asks to pipeline the innermost for, while, do or range-based for loop whose body contains it: at
 * exactly II=N (N > 0) or, bare or with II=0, at the smallest II the scheduler finds. N is a decimal number or an
 * integer constant expression, macros included, such as II=2*K or II=CONFIG_T::reuse_factor (see EvaluateConstant for
 * the values that are accepted although the language does not take them as constant); in a function template it
 * may depend on the template parameters, and each instantiation gets its own II. The same holds for the function form,
 * where the value must be at least 1. Without the pragma the scheduler already tries every innermost loop whose body is
 * one basic block after if-conversion and silently keeps the plain schedule when it fails; with it, a loop that cannot
 * be pipelined is an error (parametric_list_based). The prefix may be HLS, hls or bambu, II is case-insensitive and may
 * have spaces around '='; any other token, style, off and a second II included, is an "Unexpected token" error in the
 * loop form. The pragma may be anywhere directly in a braced loop body or right before the single statement of an
 * unbraced one. The loops nested in a pipelined loop are fully unrolled (UnrollLoopsNestedInPipelinedLoops). The next
 * stages: plugin_loopPipelineBambu.cpp binds the annotation to its loop as bambu.pipeline metadata, dumpBambuIr.cpp
 * writes it as pipeline_II on the blocks of the loop, and parametric_list_based schedules the loop. Tests:
 * loop_pipeline_*.cpp in bambu_specific_test5.
 *
 * Limitations:
 * - a loop that LLVM fully unrolls before scheduling loses the pragma silently;
 * - in a member function defined inside its class the loop form is rejected (its tokens are read at class scope);
 * - clang 8 and older take a function-scope pragma right after a loop whose last statement comes from a macro
 *   expansion as a loop pragma (PrevTokenKind), and clang 4 and 5 also one right after an unbraced loop body
 *   (IsBlockScope): compilation then stops with "Cannot bind pipeline annotation to loop";
 * - clang 8 and older, C89/gnu89 only: a pragma in the unbraced body of an if that is itself the unbraced body of a
 *   loop is taken as a loop pragma instead of being rejected (no token watcher to see the if before the ')').
 *
 * Design notes:
 *
 * - The decision is taken in HandlePragma, while the preprocessor reads the pragma, because the loop form must inject
 *   tokens there. At that point the parser is one token ahead: it is consuming the token just before the pragma, so
 *   Sema's scope stack is the scope of that token. A '{' belongs to its block (right answer), a '}' or the ';'
 *   that ends an unbraced body still has the closing scopes on the stack (wrong answer): Classify() pops them.
 * - The previous token comes from the token watcher (clang >= 9, sees macro-expanded tokens) or, before clang 9, from
 *   Parser::getEndOfPreviousToken() re-lexed from the source (a token from a macro expansion maps to the macro name).
 * - Loop body in braces: inject if(__builtin_annotation(0, "pipeline;II=N")) {}
 *   Unbraced loop body (for(...)/while(...)/do just before the pragma): inject the same tokens followed by else, so
 *   that the next statement becomes the else branch and the loop body is still that statement (without the else the
 *   if would become the body and push the statement out of the loop). The else branch is part of the injection so
 *   that a user else after the loop keeps binding to the user's if, and an if (not a switch) keeps break inside the
 *   statement bound to the loop. The else cannot be injected in a braced body: a declaration or a '}' may follow.
 * - An II expression may depend on template parameters, so its value is known only in an instantiation, long after the
 *   pragma is read. Its tokens are injected as an unevaluated operand of the annotation (TokenBuilder::Annotation), so
 *   that clang parses them in their scope and instantiates them with the function; sizeof and the cast to void keep the
 *   expression from generating code and accept any type, so that a value that is not an integer is reported here. The
 *   AST consumer evaluates the expression in each function that is not a template pattern: for the loop form
 *   ResolvePipelineIIExpressions writes the value in the annotation string, which the LLVM plugin reads as any other
 *   II; for the function form operator() finds the statement injected by HandleFunctionPragma, by the location of the
 *   II token. The expression ends at the end of the line or at the next attribute (ValueEnd). A function-form pragma
 *   with an II expression is accepted only in the function body, not before the function as one with a number: there
 *   the parameters of a function template are not declared yet.
 * - Inside a function, any other position (if/else/switch body, braced or not, plain { } block, statement expression)
 *   is an error reported here: the pragma is accepted only directly in a loop body or in a function body.
 * - Function scope (and class or file scope) goes through the generic attribute parsing to operator(), i.e. function
 *   pipelining, which rejects a pragma that is not at function scope (e.g. a lambda, or a loop of a member function
 *   defined in its class, whose tokens are read at class scope).
 */
class PipelineHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   enum class PragmaPosition
   {
      UnbracedLoopBody,
      LoopBody,
      Function,
      /// inside a function, but neither directly in a loop body nor at function scope
      Invalid
   };

   static constexpr const char* PositionError =
       "#pragma HLS pipeline must be at function scope or directly inside a loop body";
   static constexpr const char* IIExpressionPositionError =
       "#pragma HLS pipeline with an II expression must be in a function body";
   /// Value of the II attribute of the function form for operator(), when it is an expression
   static constexpr const char* IIExpressionPlaceholder = "__bambu_pipeline_ii_expression";

   CompilerInstance& _CI;
   const int _parseAction;
#if PANDA_LLVM_CLANG_MAJOR >= 9
   /// last token handed to the parser, set by the token watcher
   Token _prevTok;
   /// kind of the token before each '(' still open, and of the one before the '(' closed by the last ')'
   std::vector<tok::TokenKind> _openParens;
   tok::TokenKind _closedParenOwner = tok::unknown;
#endif
   /// location of the 'else' injected by the last unbraced-body pragma: a second pragma right after it is on the same
   /// unbraced body
   SourceLocation _injectedElseLoc;

   /// A function pipelined as a whole is scheduled as one acyclic body that starts a new invocation every II cycles,
   /// so its loops are fully unrolled.
   void unrollLoops(FunctionDecl* FD) const
   {
      if(!(_parseAction & ParseAction_Optimize))
      {
         return;
      }
      if(auto* body = FD->getBody())
      {
         RequestFullUnroll(FD->getASTContext(), body, FD);
      }
   }

   static bool isPipelineOff(const attr_map_t& attrs)
   {
      const auto it = attrs.find(key_loc_t("pipeline_style", SourceLocation()));
      return it != attrs.end() && it->second == "off";
   }

   bool isFunctionScope(const FunctionDecl* FD, const clang::SourceLocation& pragmaLoc) const
   {
      // A definition whose body is not parsed yet (late template parsing) cannot be checked.
      const auto* body = FD->getBody();
      if(!body)
      {
         return false;
      }
      for(const auto& stmt : body->children())
      {
         const auto endLoc =
#if PANDA_LLVM_CLANG_MAJOR >= 7
             stmt->getEndLoc();
#else
             stmt->getLocEnd();
#endif
         if(pragmaLoc < endLoc)
         {
            return pragmaLoc <
#if PANDA_LLVM_CLANG_MAJOR >= 7
                   stmt->getBeginLoc();
#else
                   stmt->getLocStart();
#endif
         }
      }
      return true;
   }

   /// Kind of the token the parser is consuming while the pragma is read (the token just before the pragma)
   tok::TokenKind PrevTokenKind(Preprocessor& PP, bool& isInjectedElse) const
   {
#if PANDA_LLVM_CLANG_MAJOR >= 9
      isInjectedElse =
          _injectedElseLoc.isValid() && _prevTok.is(tok::kw_else) && _prevTok.getLocation() == _injectedElseLoc;
      return _prevTok.getKind();
#else
      isInjectedElse = false;
      // The parser registers itself as the preprocessor's code completion handler; getEndOfPreviousToken() is public
      auto P = static_cast<Parser*>(PP.getCodeCompletionHandler());
      if(!P)
      {
         return tok::unknown;
      }
      const auto End = P->getEndOfPreviousToken();
      if(End.isInvalid())
      {
         return tok::unknown;
      }
      auto& SM = PP.getSourceManager();
      const auto Begin = Lexer::GetBeginningOfToken(End.getLocWithOffset(-1), SM, PP.getLangOpts());
      if(_injectedElseLoc.isValid() && Begin == _injectedElseLoc)
      {
         isInjectedElse = true;
         return tok::kw_else;
      }
      Token T;
      if(Lexer::getRawToken(Begin, T, SM, PP.getLangOpts()))
      {
         return tok::unknown;
      }
      if(T.is(tok::raw_identifier))
      {
         return T.getRawIdentifier() == "do" ? tok::kw_do :
                T.getRawIdentifier() == "else" ? tok::kw_else :
                                                 tok::identifier;
      }
      return T.getKind();
#endif
   }

   /// A block or a function body: where the scopes of a finished statement end
   static bool IsBlockScope(const Scope* S)
   {
#if PANDA_LLVM_CLANG_MAJOR >= 6
      return S->getFlags() & (Scope::CompoundStmtScope | Scope::FnScope);
#else
      // No CompoundStmtScope before clang 6: a block is a scope without statement flags. The scope of an unbraced C99
      // loop body has the same flags, so a pragma right after an unbraced loop body is taken as inside the loop.
      return (S->getFlags() & Scope::FnScope) ||
             !(S->getFlags() & (Scope::ControlScope | Scope::BreakScope | Scope::ContinueScope | Scope::SwitchScope));
#endif
   }

   PragmaPosition Classify(Preprocessor& PP) const
   {
      if(!_CI.hasSema() || !_CI.getSema().getCurScope())
      {
         return PragmaPosition::Function;
      }
      bool isInjectedElse;
      const auto prev = PrevTokenKind(PP, isInjectedElse);
      const Scope* S = _CI.getSema().getCurScope();
      const bool inFunction = S->getFnParent() != nullptr;
      // 'do': the do scope is pushed after this token, so the token itself tells the position
      if(prev == tok::kw_do || isInjectedElse)
      {
         return PragmaPosition::UnbracedLoopBody;
      }
      if(prev == tok::r_paren && inFunction)
      {
         // ')' of for(...)/while(...): the current scope is the loop scope itself, no block has been opened.
         // Any other ')' just before a pragma closes an if(...)/switch(...) header. In C89 an if has no scope of its
         // own, so after 'for(...) if(c)' the for scope is still current: the scope alone cannot tell them apart.
         bool loopHeader = S->getFlags() & Scope::ContinueScope;
#if PANDA_LLVM_CLANG_MAJOR >= 9
         loopHeader = loopHeader && (_closedParenOwner == tok::kw_for || _closedParenOwner == tok::kw_while);
#endif
         return loopHeader ? PragmaPosition::UnbracedLoopBody : PragmaPosition::Invalid;
      }
      // A user 'else': the body of an else branch (C99/C++ also leave the if scope current, handled below)
      if(prev == tok::kw_else && inFunction)
      {
         return PragmaPosition::Invalid;
      }
      // The parser pops a scope only after reading the token that follows the construct, and here that token is the
      // pragma. So when the token before the pragma ends a construct, the scopes of that construct are still on the
      // stack and must be skipped:
      // - '}': the block it closes is still current, e.g. the body of
      //      for(...) { ... }
      //      #pragma HLS pipeline      <- function scope, not the loop
      //   and so are the statements that end with that block (the for scope above, an if around it, ...).
      // - ';': the statements that end with it are still current, e.g. the scopes of an unbraced loop body:
      //      for(...)
      //         acc += x;
      //      #pragma HLS pipeline      <- function scope, not the loop
      //   Inside a braced block a ';' changes nothing: the current scope already is the block.
      if(prev == tok::r_brace)
      {
         S = S->getParent();
      }
      if(prev == tok::r_brace || prev == tok::semi)
      {
         while(S && !IsBlockScope(S))
         {
            S = S->getParent();
         }
      }
      if(!S || !(S->getFnParent()))
      {
         // Class or file scope: generic path, operator() decides
         return PragmaPosition::Function;
      }
      if(!IsBlockScope(S))
      {
         // Unbraced body of an if/else/switch (the scope of the statement, not of a block)
         return PragmaPosition::Invalid;
      }
      if(S->getFlags() & Scope::FnScope)
      {
         // Function body (a lambda body too: operator() rejects it)
         return PragmaPosition::Function;
      }
      // A braced loop body is a block whose parent is the loop scope (the C99 inner body scope is pushed only for an
      // unbraced body). Any other block (if/else/switch body, plain { }, statement expression) is not a valid position
      // and is reported as an error.
      return S->getParent() && (S->getParent()->getFlags() & Scope::ContinueScope) ? PragmaPosition::LoopBody :
                                                                                     PragmaPosition::Invalid;
   }

   /// Tokens to inject, at loc except the ones of the II expression, which keep their own location
   class TokenBuilder
   {
      Preprocessor& PP;
      const SourceLocation loc;

    public:
      llvm::SmallVector<Token, 32> Toks;

      TokenBuilder(Preprocessor& _PP, SourceLocation _loc) : PP(_PP), loc(_loc)
      {
      }

      void Ident(llvm::StringRef Name)
      {
         Token T;
         T.startToken();
         IdentifierInfo* IInfo = PP.getIdentifierInfo(Name);
         T.setIdentifierInfo(IInfo);
         T.setKind(IInfo->getTokenID());
         T.setLocation(loc);
         Toks.push_back(T);
      }

      void Punct(tok::TokenKind K)
      {
         Token T;
         T.startToken();
         T.setKind(K);
         T.setLocation(loc);
         Toks.push_back(T);
      }

      void Literal(tok::TokenKind K, llvm::StringRef Text)
      {
         Token T;
         T.startToken();
         T.setKind(K);
         PP.CreateString(Text, T);
         T.setLocation(loc);
         Toks.push_back(T);
      }

      /// __builtin_annotation(0, "Annot"), or with an II expression
      /// __builtin_annotation(0 * sizeof(((void)(<expression>), 0)), "Annot"): the expression is an unevaluated
      /// operand of any type (see PipelineIIExpression), and the value of the call is 0 in both cases.
      void Annotation(const std::string& Annot, llvm::ArrayRef<Token> IIExpr)
      {
         Ident("__builtin_annotation");
         Punct(tok::l_paren);
         Literal(tok::numeric_constant, "0");
         if(!IIExpr.empty())
         {
            Punct(tok::star);
            Ident("sizeof");
            Punct(tok::l_paren);
            Punct(tok::l_paren);
            Punct(tok::l_paren);
            Ident("void");
            Punct(tok::r_paren);
            Punct(tok::l_paren);
            Toks.append(IIExpr.begin(), IIExpr.end());
            Punct(tok::r_paren);
            Punct(tok::comma);
            Literal(tok::numeric_constant, "0");
            Punct(tok::r_paren);
            Punct(tok::r_paren);
         }
         Punct(tok::comma);
         Literal(tok::string_literal, "\"" + Annot + "\"");
         Punct(tok::r_paren);
      }
   };

   /// Pushes Toks in front of the tokens still to be read. The tokens of the pragma line, an II expression included,
   /// have already been macro-expanded when the line was read.
   static void EnterTokens(Preprocessor& PP, llvm::ArrayRef<Token> Toks, bool DisableMacroExpansion, bool IsReinject)
   {
      auto Buffer = make_unique<Token[]>(Toks.size());
      std::copy(Toks.begin(), Toks.end(), Buffer.get());
      PP.EnterTokenStream(std::move(Buffer), Toks.size(), DisableMacroExpansion
#if PANDA_LLVM_CLANG_MAJOR >= 9
                          ,
                          IsReinject
#endif
      );
#if PANDA_LLVM_CLANG_MAJOR < 9
      (void)IsReinject;
#endif
   }

   /// The rest of the pragma line, up to and including its eod
   static void LexLine(Preprocessor& PP, llvm::SmallVectorImpl<Token>& line)
   {
      Token Tok;
      do
      {
         PP.Lex(Tok);
         line.push_back(Tok);
      } while(Tok.isNot(tok::eod));
   }

   static bool IsAttribute(const Token& T, const char* name)
   {
      return T.is(tok::identifier) && iequals(T.getIdentifierInfo()->getName().str(), name);
   }

   /// The value of an attribute, starting at line[begin], is an expression: it ends at the end of the line or at the
   /// next attribute outside parentheses, brackets and braces, i.e. an identifier followed by '=' (an assignment is
   /// never a constant expression) or, after the end of an operand, one of the attributes without a value. A '>' ends
   /// an operand only when it closes the '<' of a template argument list, i.e. a '<' after an identifier, and what
   /// follows is the end of the line or another identifier: off is an attribute in "II=v<int> off" and an operand in
   /// "II=K > off" and "II=A < B && B > off ? 2 : 3". Only a comparison that is the whole value, as in
   /// "II=A < B && B > off", is misread, and must be in parentheses. On success end is the index of the token that
   /// follows the value, otherwise the one of a parenthesis, bracket or brace that is not balanced.
   static bool ValueEnd(const llvm::SmallVectorImpl<Token>& line, size_t begin, size_t& end)
   {
      std::vector<size_t> open;
      // template argument lists still open outside parentheses, brackets and braces
      unsigned angles = 0;
      bool closesAngle = false;
      const auto closes = [&](const Token& T) {
         return !open.empty() && T.is(line[open.back()].is(tok::l_paren)  ? tok::r_paren :
                                      line[open.back()].is(tok::l_square) ? tok::r_square :
                                                                            tok::r_brace);
      };
      for(end = begin; line[end].isNot(tok::eod); ++end)
      {
         const auto& T = line[end];
         const bool afterTemplateId = closesAngle;
         closesAngle = false;
         if(open.empty() && end > begin && T.is(tok::less) && line[end - 1].is(tok::identifier))
         {
            ++angles;
         }
         else if(open.empty() && angles && T.isOneOf(tok::greater, tok::greatergreater))
         {
            angles -= T.is(tok::greatergreater) && angles > 1 ? 2 : 1;
            closesAngle = true;
         }
         else if(T.isOneOf(tok::l_paren, tok::l_square, tok::l_brace))
         {
            open.push_back(end);
         }
         else if(T.isOneOf(tok::r_paren, tok::r_square, tok::r_brace))
         {
            if(!closes(T))
            {
               return false;
            }
            open.pop_back();
         }
         else if(open.empty() && end > begin && T.is(tok::identifier) &&
                 (line[end + 1].is(tok::equal) ||
                  (((afterTemplateId && line[end + 1].isOneOf(tok::eod, tok::identifier)) ||
                    line[end - 1].isOneOf(tok::identifier, tok::numeric_constant, tok::r_paren, tok::r_square,
                                          tok::r_brace)) &&
                   (IsAttribute(T, "off") || IsAttribute(T, "II") || IsAttribute(T, "style")))))
         {
            return true;
         }
      }
      if(!open.empty())
      {
         end = open.back();
         return false;
      }
      return true;
   }

   /// True when the value line[begin, end) needs to be evaluated as an expression: anything but a single number
   static bool IsIIExpression(const llvm::SmallVectorImpl<Token>& line, size_t begin, size_t end)
   {
      return end > begin && !(end == begin + 1 && line[begin].is(tok::numeric_constant));
   }

   void InjectLoopAnnotation(Preprocessor& PP, const Token& PragmaTok, PragmaPosition pos, const std::string& Annot,
                             llvm::ArrayRef<Token> IIExpr)
   {
      const auto loc = PragmaTok.getLocation();
      TokenBuilder B(PP, loc);
      // if(__builtin_annotation(0, "pipeline;II=N")) {} [else]
      // {} and not ;: without an else, an empty ; body on the pragma line triggers -Wempty-body
      B.Ident("if");
      B.Punct(tok::l_paren);
      B.Annotation(Annot, IIExpr);
      B.Punct(tok::r_paren);
      B.Punct(tok::l_brace);
      B.Punct(tok::r_brace);
      if(pos == PragmaPosition::UnbracedLoopBody)
      {
         B.Ident("else");
         _injectedElseLoc = loc;
      }
      EnterTokens(PP, B.Toks, /*DisableMacroExpansion=*/true, /*IsReinject=*/false);
   }

   /// Function form: the attributes go through the generic parsing to operator(). An II expression is replaced there
   /// by IIExpressionPlaceholder, and it is injected in the function body as the unevaluated statement
   ///    static_assert(sizeof(__builtin_annotation(0 * sizeof(((void)(<expression>), 0)),
   ///                                              "function pipeline;II=expression")), "");
   /// at the location of the II attribute, where operator() finds it and evaluates it in each instantiation. Its
   /// condition is always true. A static_assert is also a member declaration, so that a pragma before a member function
   /// is reported by operator() and not by the parser.
   bool HandleFunctionPragma(Preprocessor& PP, const Token& PragmaTok)
   {
      llvm::SmallVector<Token, 16> line;
      LexLine(PP, line);
      size_t ii = 0;
      while(ii + 2 < line.size() && !(IsAttribute(line[ii], "II") && line[ii + 1].is(tok::equal)))
      {
         ++ii;
      }
      size_t end = ii + 2;
      if(ii + 2 < line.size())
      {
         if(!ValueEnd(line, ii + 2, end))
         {
            ReportError(line[end].getLocation(), "Unexpected token");
            return true;
         }
      }
      // Without Sema nothing is parsed: the attributes are read as they are
      if(ii + 2 >= line.size() || !IsIIExpression(line, ii + 2, end) || !_CI.hasSema())
      {
         EnterTokens(PP, line, /*DisableMacroExpansion=*/true, /*IsReinject=*/true);
         return false;
      }
      // The body of a member function defined in its class is read at class scope and parsed after the class
      const auto* S = _CI.getSema().getCurScope();
      while(S && S->isTemplateParamScope())
      {
         // a member template
         S = S->getParent();
      }
      if(!S || !(S->getFnParent() || S->isClassScope()))
      {
         ReportError(PragmaTok.getLocation(), IIExpressionPositionError);
         return true;
      }
      const auto loc = line[ii].getLocation();
      TokenBuilder carrier(PP, loc);
      // _Static_assert is an extension in the languages that have no static_assert
      carrier.Ident(PP.getLangOpts().CPlusPlus11 ? "static_assert" : "_Static_assert");
      carrier.Punct(tok::l_paren);
      carrier.Ident("sizeof");
      carrier.Punct(tok::l_paren);
      carrier.Annotation(FunctionPipelineIIExpression,
                         llvm::ArrayRef<Token>(line.begin() + static_cast<std::ptrdiff_t>(ii) + 2,
                                               line.begin() + static_cast<std::ptrdiff_t>(end)));
      carrier.Punct(tok::r_paren);
      carrier.Punct(tok::comma);
      carrier.Literal(tok::string_literal, "\"\"");
      carrier.Punct(tok::r_paren);
      carrier.Punct(tok::semi);
      EnterTokens(PP, carrier.Toks, /*DisableMacroExpansion=*/true, /*IsReinject=*/false);

      // Read first: the pragma line with the placeholder as value of II
      llvm::SmallVector<Token, 16> attrs(line.begin(), line.begin() + static_cast<std::ptrdiff_t>(ii) + 2);
      // The generic parsing reads the spelling of a token from its location: the placeholder is spelled in the
      // scratch buffer
      Token placeholder;
      placeholder.startToken();
      placeholder.setIdentifierInfo(PP.getIdentifierInfo(IIExpressionPlaceholder));
      placeholder.setKind(tok::identifier);
      PP.CreateString(IIExpressionPlaceholder, placeholder);
      attrs.push_back(placeholder);
      attrs.append(line.begin() + static_cast<std::ptrdiff_t>(end), line.end());
      EnterTokens(PP, attrs, /*DisableMacroExpansion=*/true, /*IsReinject=*/true);
      return false;
   }

 public:
   PipelineHLSPragmaHandler(CompilerInstance& CI, PrintingPolicy& pp, int ParseAction,
                            std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(CI.getASTContext(), pp, func_attributes),
         HLSPragmaParser(),
         _CI(CI),
         _parseAction(ParseAction)
   {
#if PANDA_LLVM_CLANG_MAJOR >= 9
      _prevTok.startToken();
#endif
   }
   ~PipelineHLSPragmaHandler() = default;

#if PANDA_LLVM_CLANG_MAJOR >= 9
   /// Called by the token watcher for every token handed to the parser
   void TokenSeen(const Token& T)
   {
      if(T.is(tok::l_paren))
      {
         _openParens.push_back(_prevTok.getKind());
      }
      else if(T.is(tok::r_paren) && !_openParens.empty())
      {
         _closedParenOwner = _openParens.back();
         _openParens.pop_back();
      }
      _prevTok = T;
   }
#endif

   bool HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                     PragmaIntroducer
#else
                     PragmaIntroducerKind
#endif
                         Introducer,
                     Token& PragmaTok, Token& PipelineTok) override
   {
      // Classify before lexing anything else: the position is the one of the token just before the pragma
      const auto pos = Classify(PP);
      if(pos == PragmaPosition::Function)
      {
         return HandleFunctionPragma(PP, PragmaTok);
      }

      // On an early return the preprocessor discards the rest of the pragma line
      if(pos == PragmaPosition::Invalid)
      {
         ReportError(PragmaTok.getLocation(), PositionError);
         return true;
      }

      // Bare pragma, or exactly one II = <value>. The whole line must be read before injecting tokens.
      llvm::SmallVector<Token, 16> line;
      LexLine(PP, line);
      std::string Annot = "pipeline";
      llvm::ArrayRef<Token> IIExpr;
      if(line.front().isNot(tok::eod))
      {
         size_t end = 0;
         if(!IsAttribute(line[0], "II"))
         {
            end = 0;
         }
         else if(line[1].isNot(tok::equal))
         {
            end = 1;
         }
         else if(ValueEnd(line, 2, end) && end > 2 && line[end].is(tok::eod))
         {
            end = line.size();
         }
         if(end < line.size())
         {
            ReportError(line[end].getLocation(), "Unexpected token");
            return true;
         }
         end = line.size() - 1;
         if(IsIIExpression(line, 2, end))
         {
            Annot = LoopPipelineIIExpression;
            IIExpr = llvm::ArrayRef<Token>(line.begin() + 2, line.begin() + static_cast<std::ptrdiff_t>(end));
         }
         else
         {
            // numeric_constant also covers 2.5, 0x2, 2u: only a decimal integer is accepted (0 = bare pragma)
            unsigned II;
            if(llvm::StringRef(PP.getSpelling(line[2])).getAsInteger(10, II))
            {
               ReportError(line[2].getLocation(), "Loop pipelining initiation interval must be a decimal integer");
               return true;
            }
            Annot += ";II=" + std::to_string(II);
         }
      }

      if(_parseAction & ParseAction_Optimize)
      {
         InjectLoopAnnotation(PP, PragmaTok, pos, Annot, IIExpr);
      }
      return true;
   }

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      if(!(_parseAction & ParseAction_Analyze))
      {
         return;
      }
      if(!isFunctionScope(FD, p.pragmaLoc))
      {
         // Also reached by a loop inside a member function defined in its class: its tokens are read at class scope
         ReportError(p.pragmaLoc, PositionError);
         return;
      }
      // On a function template the pragma is only checked, and its loops are given the unroll requests that the
      // instantiations inherit: the consumer analyzes the pragma again for each instantiation, which records it.
      attr_map_t pattern_attrs;
      auto& func_attr = FD->isDependentContext() ? pattern_attrs : GetFuncAttr(FD).attrs;
      for(const auto& attr : p.attrs)
      {
         auto value = attr.second;
         if(iequals(attr.first.id, "style"))
         {
            if(!(iequals(attr.second, "stp") || iequals(attr.second, "flp") || iequals(attr.second, "frp")))
            {
               ReportError(attr.first.loc, "Not supported function pipelining style");
            }
         }
         else if(iequals(attr.first.id, "II"))
         {
            // The initiation interval is read back as an unsigned: reject what does not fit instead of letting it
            // saturate or wrap.
            std::uint32_t ii = 0;
            if(attr.second == IIExpressionPlaceholder)
            {
               // The expression is evaluated in each instantiation, not on the template pattern
               llvm::SmallVector<const CallExpr*, 1> calls;
               CollectPipelineIIAnnotations(FD->getBody(), FunctionPipelineIIExpression, calls);
               const auto call = std::find_if(calls.begin(), calls.end(), [&](const CallExpr* candidate) {
                  return candidate->getExprLoc() == attr.first.loc;
               });
               if(call == calls.end())
               {
                  // In the body, clang has already reported why the expression could not be parsed
                  const auto body = FD->getBody()->getSourceRange();
                  const bool inBody = body.getBegin() < attr.first.loc && attr.first.loc < body.getEnd();
                  ReportError(attr.first.loc, inBody ? "#pragma HLS pipeline: the II expression is not valid" :
                                                       IIExpressionPositionError);
                  continue;
               }
               if(EvaluatePipelineII(_CI, *call, FD, 1, ii) != PipelineIIValue::Known)
               {
                  continue;
               }
            }
            else if(panda::utility::parse_bounded_ascii_decimal(attr.second, 1U,
                                                                std::numeric_limits<std::uint32_t>::max(),
                                                                ii) != panda::utility::bounded_decimal_result::valid)
            {
               ReportError(attr.first.loc, "Pipelining initiation interval must be an integer in [1,4294967295]");
               continue;
            }
            value = std::to_string(ii);
         }
         else if(iequals(attr.first.id, "off"))
         {
            if(attr.second.size())
            {
               ReportError(attr.first.loc, "Unexpected argument value");
            }
            func_attr[key_loc_t("pipeline_style", attr.first.loc)] = "off";
            continue;
         }
         else
         {
            ReportError(attr.first.loc, "Unexpected attribute");
            continue;
         }
         auto it_new = func_attr.emplace(key_loc_t("pipeline_" + to_lower(attr.first.id), attr.first.loc), value);
         if(!it_new.second)
         {
            ReportDuplicate(attr.first.loc, it_new.first->first.loc,
                            "Duplicate definition of attribute '" + attr.first.id + "'");
         }
      }
      func_attr.emplace(key_loc_t("pipeline_ii", p.loc), "1");
      func_attr.emplace(key_loc_t("pipeline_style", p.loc), "frp");
      if(!isPipelineOff(func_attr))
      {
         unrollLoops(FD);
      }
   }

   bool allowDependentFunctionDecl() const override
   {
      return true;
   }

   bool requiresDefinition() const override
   {
      return true;
   }

   static const char* PragmaKeyword;
};
const char* PipelineHLSPragmaHandler::PragmaKeyword = "pipeline";

class InlineHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   /// The pragma of a function template is analyzed on the template and again on each instantiation, which may already
   /// carry the attribute instantiated from the template.
   static void addAlwaysInline(FunctionDecl* FD)
   {
      if(FD->hasAttr<AlwaysInlineAttr>())
      {
         return;
      }
#if PANDA_LLVM_CLANG_MAJOR >= 10
      FD->addAttr(AlwaysInlineAttr::CreateImplicit(FD->getASTContext()));
#else
      FD->addAttr(
          AlwaysInlineAttr::CreateImplicit(FD->getASTContext(), AlwaysInlineAttr::Spelling::Keyword_forceinline));
#endif
   }

 public:
   InlineHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }
   ~InlineHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      if(p.attrs.size() > 1)
      {
         ReportError(p.loc, "Unexpected attributes");
         return;
      }
      else if(p.attrs.size() == 1)
      {
         const auto& attr = *p.attrs.begin();
         if(iequals(attr.first.id, "recursive"))
         {
            addAlwaysInline(FD);
            FD->dropAttr<NoInlineAttr>();
         }
         else if(iequals(attr.first.id, "off"))
         {
            if(!FD->hasAttr<NoInlineAttr>())
            {
               FD->addAttr(NoInlineAttr::CreateImplicit(FD->getASTContext()));
            }
            FD->dropAttr<AlwaysInlineAttr>();
         }
         else
         {
            ReportError(attr.first.loc, "Unknown inline mode");
            return;
         }
         if(!FD->isDependentContext())
         {
            GetFuncAttr(FD).attrs.emplace(key_loc_t("inline", attr.first.loc), to_lower(attr.first.id));
         }
      }
      else
      {
         addAlwaysInline(FD);
         if(!FD->isDependentContext())
         {
            GetFuncAttr(FD).attrs.emplace(key_loc_t("inline", p.loc), "self");
         }
      }
   }

   bool allowDependentFunctionDecl() const override
   {
      return true;
   }

   void finalize(FunctionDecl* FD) override
   {
      std::string inline_attr;
      if(FD->hasAttr<NoInlineAttr>())
      {
         inline_attr = "off";
      }
      else if(FD->hasAttr<AlwaysInlineAttr>())
      {
         inline_attr = "self";
      }
      if(inline_attr.size())
      {
         GetFuncAttr(FD).attrs.emplace(key_loc_t("inline", FD->getLocation()), inline_attr);
      }
   }

   static const char* PragmaKeyword;
};
const char* InlineHLSPragmaHandler::PragmaKeyword = "inline";

#if PANDA_LLVM_CLANG_MAJOR < 16
namespace
{
   struct PragmaLoopHintInfo
   {
      Token PragmaName;
      Token Option;
      ArrayRef<Token> Toks;
   };
} // end anonymous namespace
#endif

class UnrollHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   bool HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                     PragmaIntroducer
#else
                     PragmaIntroducerKind
#endif
                         Introducer,
                     Token& PragmaTok, Token& UnrollTok0) override
   {
      Token Tok;
      bool disable_unroll = false;
      Token UnrollFactor;
      UnrollFactor.startToken();

      for(PP.Lex(Tok); Tok.isNot(tok::eod);)
      {
         const auto id = PP.getSpelling(Tok);
         if(iequals(id, "factor"))
         {
            PP.Lex(Tok);
            if(Tok.is(tok::equal))
            {
               PP.Lex(Tok);
               if(Tok.is(tok::numeric_constant))
               {
                  UnrollFactor = Tok;
                  PP.Lex(Tok);
                  continue;
               }
            }
         }
         else if(iequals(id, "off"))
         {
            PP.Lex(Tok);
            if(Tok.is(tok::equal))
            {
               PP.Lex(Tok);

               if(Tok.is(tok::kw_true))
               {
                  disable_unroll = true;
               }
               else
               {
                  const auto idTrue = PP.getSpelling(Tok);
                  if(iequals(idTrue, "true"))
                  {
                     disable_unroll = true;
                  }
               }
               if(disable_unroll)
               {
                  PP.Lex(Tok);
                  continue;
               }
            }
         }
         ReportError(Tok.getLocation(), "Unexpected token");
         return true;
      }

      auto* Info = new(PP.getPreprocessorAllocator()) PragmaLoopHintInfo;
      Token UnrollTok = UnrollTok0;
      if(disable_unroll)
      {
         UnrollTok.setIdentifierInfo(PP.getIdentifierInfo("nounroll"));
      }
      else
      {
         UnrollTok.setIdentifierInfo(PP.getIdentifierInfo("unroll"));
      }
      Info->PragmaName = UnrollTok;
      Info->Option.startToken();
      if(UnrollFactor.isNot(tok::unknown))
      {
         SmallVector<Token, 2> ValueList;

         Token EOFTok;
         EOFTok.startToken();
         EOFTok.setKind(tok::eof);
         EOFTok.setLocation(Tok.getLocation());

         ValueList.push_back(UnrollFactor);
         ValueList.push_back(EOFTok);
#if PANDA_LLVM_CLANG_MAJOR >= 9
         for(auto& T : ValueList)
         {
            T.setFlag(Token::IsReinjected);
         }
#endif
         Info->Toks =
#if PANDA_LLVM_CLANG_MAJOR > 13
             ArrayRef(ValueList).copy(PP.getPreprocessorAllocator());
#else
             makeArrayRef(ValueList).copy(PP.getPreprocessorAllocator());
#endif
      }
      auto TokenArray = make_unique<Token[]>(1);
      TokenArray[0].startToken();
      TokenArray[0].setKind(tok::annot_pragma_loop_hint);
      TokenArray[0].setLocation(Info->PragmaName.getLocation());
      TokenArray[0].setAnnotationEndLoc(Info->PragmaName.getLocation());
      TokenArray[0].setAnnotationValue(static_cast<void*>(Info));
      PP.EnterTokenStream(std::move(TokenArray), 1,
                          /*DisableMacroExpansion=*/false
#if PANDA_LLVM_CLANG_MAJOR >= 9
                          ,
                          /*IsReinject=*/false
#endif
      );

      return true;
   }

 public:
   UnrollHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }

   ~UnrollHLSPragmaHandler() = default;

   static const char* PragmaKeyword;
};
const char* UnrollHLSPragmaHandler::PragmaKeyword = "unroll";

class DataflowHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   int _parseAction;

   void forceNoInline(FunctionDecl* FD) const
   {
      if(_parseAction & ParseAction_Optimize)
      {
         if(!FD->hasAttr<NoInlineAttr>())
         {
            FD->addAttr(NoInlineAttr::CreateImplicit(FD->getASTContext()));
            FD->dropAttr<AlwaysInlineAttr>();
         }
         FD->dropAttr<InternalLinkageAttr>();
      }
   }

 public:
   DataflowHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, int ParseAction,
                            std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser(), _parseAction(ParseAction)
   {
   }
   ~DataflowHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      for(auto& attr : p.attrs)
      {
         ReportError(attr.first.loc, "Unexpected attribute");
      }
      GetFuncAttr(FD).attrs.emplace(key_loc_t("dataflow_top", p.loc), "1");
   }

   void finalize(FunctionDecl* FD) override
   {
      if(FD->isDependentContext())
      {
         return;
      }
      const auto functionSym = MangledName(FD);
      if(_func_attributes.find(functionSym) != _func_attributes.end())
      {
         auto& attrs = _func_attributes.find(functionSym)->second.attrs;
         if(attrs.find(key_loc_t("dataflow_top", SourceLocation())) != attrs.end() &&
            attrs.find(key_loc_t("dataflow_top", SourceLocation()))->second == "1")
         {
            bool hasModule = false;
            LLVM_DEBUG(dbgs() << "DATAFLOW: " << functionSym << "\n");
            forceNoInline(FD);

#if PANDA_LLVM_CLANG_MAJOR < 11
            for(auto* stmt : FD->getBody()->children())
            {
               if(auto callExpr = dyn_cast<CallExpr>(stmt))
               {
                  const auto calleeDecl = callExpr->getDirectCallee();
                  if(calleeDecl && !calleeDecl->isConstexpr())
                  {
                     LLVM_DEBUG(dbgs() << " -> " << MangledName(calleeDecl) << "\n");
                     GetFuncAttr(calleeDecl).attrs[key_loc_t("dataflow_module", SourceLocation())] = "1";
                     GetFuncAttr(calleeDecl).attrs[key_loc_t("inline", SourceLocation())] = "off";
                     forceNoInline(calleeDecl);

                     hasModule = true;
                  }
                  else if(callExpr->isTypeDependent())
                  {
                     return;
                  }
               }
            }
#else
            CallGraph CG;
            CG.addToCallGraph(FD);
            for(auto callee : *CG.getOrInsertNode(FD))
            {
               auto calleeDecl = (*callee).getDecl()->getAsFunction();
               if(calleeDecl && !calleeDecl->isConstexpr())
               {
                  LLVM_DEBUG(dbgs() << " -> " << MangledName(calleeDecl) << "\n");
                  GetFuncAttr(calleeDecl).attrs[key_loc_t("dataflow_module", SourceLocation())] = "1";
                  GetFuncAttr(calleeDecl).attrs[key_loc_t("inline", SourceLocation())] = "off";
                  forceNoInline(calleeDecl);
                  hasModule = true;
               }
            }
            if(!hasModule)
            {
               ReportError(FD->getLocation(), "Dataflow function has no valid submodule");
               return;
            }
#endif
         }
      }
   }

   static const char* PragmaKeyword;
};
const char* DataflowHLSPragmaHandler::PragmaKeyword = "dataflow";

class CacheHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
 public:
   CacheHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }
   ~CacheHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      auto bundleName = p.attrs.find(key_loc_t("bundle", SourceLocation()));
      if(bundleName == p.attrs.end())
      {
         ReportError(p.loc, "Missing bundle name");
         return;
      }
      auto& iface = GetFuncAttr(FD).ifaces.bundles[bundleName->second];
      for(const auto& attr : p.attrs)
      {
         if(iequals(attr.first.id, "bundle"))
         {
            iface.emplace(key_loc_t("global", attr.first.loc), "1");
            iface.emplace(key_loc_t("name", attr.first.loc), attr.second);
            continue;
         }
         else if(iequals(attr.first.id, "bus_size"))
         {
            auto bus_size = std::stoi(attr.second);
            if(bus_size < 32 || bus_size > 1024 || (bus_size & (bus_size - 1)) != 0)
            {
               ReportError(attr.first.loc, "Invalid cache bus size");
               continue;
            }
         }
         else if(iequals(attr.first.id, "ways"))
         {
            if(std::stoi(attr.second) <= 0)
            {
               ReportError(attr.first.loc, "Invalid cache way count");
               continue;
            }
         }
         else if(iequals(attr.first.id, "line_count"))
         {
            if(std::stoi(attr.second) <= 0)
            {
               ReportError(attr.first.loc, "Invalid cache line count");
               continue;
            }
         }
         else if(iequals(attr.first.id, "line_size"))
         {
            if(std::stoi(attr.second) <= 0)
            {
               ReportError(attr.first.loc, "Invalid cache line size");
               continue;
            }
         }
         else if(iequals(attr.first.id, "num_write_outstanding"))
         {
            if(std::stoi(attr.second) <= 0)
            {
               ReportError(attr.first.loc, "Invalid number of outstanding write operations");
               continue;
            }
         }
         else if(iequals(attr.first.id, "rep_policy"))
         {
            if(attr.second != "lru" && attr.second != "tree")
            {
               ReportError(attr.first.loc, "Invalid cache replacement policy");
               continue;
            }
         }
         else if(iequals(attr.first.id, "write_policy"))
         {
            if(attr.second != "wb" && attr.second != "wt")
            {
               ReportError(attr.first.loc, "Invalid cache write policy");
               continue;
            }
         }
         else
         {
            ReportError(attr.first.loc, "Unexpected attribute");
            continue;
         }
         iface.emplace(key_loc_t("global", attr.first.loc), "1");
         auto it_new = iface.emplace(key_loc_t("cache_" + attr.first.id, attr.first.loc), attr.second);
         if(!it_new.second)
         {
            ReportDuplicate(attr.first.loc, it_new.first->first.loc,
                            "Duplicate definition of attribute '" + attr.first.id + "'");
         }
      }
      if(iface.find(key_loc_t("cache_line_count", SourceLocation())) == iface.end())
      {
         ReportError(p.loc, "Missing cache line count attribute");
         return;
      }
      if(iface.find(key_loc_t("cache_line_size", SourceLocation())) == iface.end())
      {
         ReportError(p.loc, "Missing cache line size attribute");
         return;
      }
   }

   void finalize(FunctionDecl* FD) override
   {
      const auto functionSym = MangledName(FD);
      const auto funcIt = _func_attributes.find(functionSym);
      if(funcIt == _func_attributes.end())
      {
         return;
      }
      auto& func_ifaces = funcIt->second.ifaces;
      for(const auto& bundle : func_ifaces.bundles)
      {
         const auto& iface = bundle.second;
         if(iface.find(key_loc_t("cache_line_count", SourceLocation())) != iface.end() &&
            iface.find(key_loc_t("mode", SourceLocation())) == iface.end())
         {
            auto nameAttr = iface.find(key_loc_t("name", SourceLocation()));
            const auto loc = nameAttr != iface.end() ? nameAttr->first.loc : FD->getLocation();
            ReportError(loc, "Cache pragma references unknown interface bundle '" + bundle.first + "'");
         }
      }
   }

   static const char* PragmaKeyword;
};
const char* CacheHLSPragmaHandler::PragmaKeyword = "cache";

class BusHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
 public:
   BusHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp, std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }
   ~BusHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      auto& iface = GetFuncAttr(FD).ifaces.bundles["bus"];
      iface.emplace(key_loc_t("name", SourceLocation()), "bus");
      iface.emplace(key_loc_t("global", SourceLocation()), "1");
      for(const auto& attr : p.attrs)
      {
         if(iequals(attr.first.id, "bank_number"))
         {
            auto bank_number = std::stoi(attr.second);
            if((bank_number & (bank_number - 1)) != 0 || bank_number <= 0)
            {
               ReportError(attr.first.loc, "Invalid bank number");
               continue;
            }
         }
         else if(iequals(attr.first.id, "chunk_size"))
         {
            auto bank_chunk = std::stoi(attr.second);
            if((bank_chunk & (bank_chunk - 1)) != 0 || bank_chunk <= 0)
            {
               ReportError(attr.first.loc, "Invalid bank chunk");
               continue;
            }
         }
         else if(iequals(attr.first.id, "mode"))
         {
            if(attr.second != "m_axi" && attr.second != "minimal")
            {
               ReportError(attr.first.loc, "Invalid bus mode");
               continue;
            }
         }
         else
         {
            ReportError(attr.first.loc, "Unexpected attribute");
            continue;
         }
         iface.emplace(key_loc_t("global", attr.first.loc), "1");
         auto it_new = iface.emplace(key_loc_t(attr.first.id, attr.first.loc), attr.second);
         if(!it_new.second)
         {
            ReportDuplicate(attr.first.loc, it_new.first->first.loc,
                            "Duplicate definition of attribute '" + attr.first.id + "'");
         }
      }
      iface.emplace(key_loc_t("alignment", SourceLocation()), "1");
      iface.emplace(key_loc_t("bank_number", SourceLocation()), "0");
      iface.emplace(key_loc_t("mode", SourceLocation()), "minimal");
   }

   static const char* PragmaKeyword;
};
const char* BusHLSPragmaHandler::PragmaKeyword = "bus";

class InterfaceHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   CompilerInstance& _CI;
   SourceManager& _SM;
   int _parseAction;

   static const std::map<std::string, std::string> _ifMapper;

   const NamedDecl* getBaseTypeDecl(const QualType& qt) const
   {
      const clang::Type* ty = qt.getTypePtr();
      NamedDecl* ND = nullptr;

      if(ty->isPointerType() || ty->isReferenceType())
      {
         return getBaseTypeDecl(ty->getPointeeType());
      }
      if(isa<ElaboratedType>(ty))
      {
         return getBaseTypeDecl(ty->getAs<ElaboratedType>()->getNamedType());
      }
      if(isa<TypedefType>(ty) || ty->getTypeClass() == clang::Type::Typedef)
      {
         return getBaseTypeDecl(ty->getAs<TypedefType>()->getDecl()->getUnderlyingType());
      }
      if(ty->isRecordType())
      {
         ND = ty->getAs<RecordType>()->getDecl();
      }
      else if(ty->isEnumeralType())
      {
         ND = ty->getAs<EnumType>()->getDecl();
      }
      else if(ty->isArrayType())
      {
         return getBaseTypeDecl(ty->castAsArrayTypeUnsafe()->getElementType());
      }
      return ND;
   }

   QualType RemoveTypedef(QualType t) const
   {
      if(t->getTypeClass() == clang::Type::Typedef)
      {
         return RemoveTypedef(t->getAs<TypedefType>()->getDecl()->getUnderlyingType());
      }
      else if(t->getTypeClass() == clang::Type::Elaborated && !t->isClassType())
      {
         return RemoveTypedef(t->getAs<ElaboratedType>()->getNamedType());
      }
      return t;
   }

   std::string GetTypeNameCanonical(const QualType& t, const PrintingPolicy& pp) const
   {
      auto typeName = t->getCanonicalTypeInternal().getAsString(pp);
      const auto key = std::string("class ");
      const auto constkey = std::string("const class ");
      if(typeName.find(key) == 0)
      {
         typeName = typeName.substr(key.size());
      }
      else if(typeName.find(constkey) == 0)
      {
         typeName = typeName.substr(constkey.size());
      }
      return typeName;
   }

   std::string getIncludePaths(const QualType& type)
   {
      std::string includes;
      if(const auto BTD = getBaseTypeDecl(type))
      {
         const auto include_file = _SM.getPresumedLoc(BTD->getSourceRange().getBegin(), false).getFilename();
         includes = include_file;
      }
      const auto tmpl_decl = dyn_cast_or_null<ClassTemplateSpecializationDecl>(type->getAsTagDecl());
      if(tmpl_decl)
      {
         const auto& args = tmpl_decl->getTemplateArgs();
         for(auto i = 0U; i < args.size(); ++i)
         {
            const auto& argT = args[i];
            if(argT.getKind() == TemplateArgument::ArgKind::Type)
            {
               if(const auto BTD = getBaseTypeDecl(argT.getAsType()))
               {
                  const auto include_file = _SM.getPresumedLoc(BTD->getSourceRange().getBegin(), false).getFilename();
                  includes += std::string(";") + include_file;
               }
            }
         }
      }
      return includes;
   }

   void materializeCompleteTypeImpl(const SourceLocation& loc, QualType T, std::set<const clang::Type*>& visited) const
   {
      auto& ASTContext = _CI.getASTContext();
      T = T.IgnoreParens().getLocalUnqualifiedType();
      if(T.isNull() || T->isDependentType() || T->isVoidType() || T->isFunctionType())
      {
         return;
      }

      if(T->isReferenceType())
      {
         return;
      }
      if(T->isPointerType())
      {
         return;
      }
      if(const auto* ET = T->getAs<ElaboratedType>())
      {
         materializeCompleteTypeImpl(loc, ET->getNamedType(), visited);
         return;
      }
      if(const auto* TT = T->getAs<TypedefType>())
      {
         materializeCompleteTypeImpl(loc, TT->getDecl()->getUnderlyingType(), visited);
         return;
      }

      const auto* canonicalType = T.getCanonicalType().getTypePtrOrNull();
      if(!canonicalType || !visited.insert(canonicalType).second)
      {
         return;
      }

      if(const auto* AT = ASTContext.getAsArrayType(T))
      {
         materializeCompleteTypeImpl(loc, AT->getElementType(), visited);
      }

      const auto payloadType = getChannelPayloadType(T);
      if(!payloadType.isNull())
      {
         materializeCompleteTypeImpl(loc, payloadType, visited);
      }

      if(const auto* specializationDecl = dyn_cast_or_null<ClassTemplateSpecializationDecl>(T->getAsTagDecl()))
      {
         const auto& templateArgs = specializationDecl->getTemplateArgs();
         for(unsigned i = 0; i < templateArgs.size(); ++i)
         {
            const auto& arg = templateArgs[i];
            if(arg.getKind() == TemplateArgument::ArgKind::Type)
            {
               materializeCompleteTypeImpl(loc, arg.getAsType(), visited);
            }
         }
      }

      (void)_CI.getSema().RequireCompleteType(loc, T, /*DiagID=*/0);
   }

   void materializeCompleteType(const SourceLocation& loc, QualType T) const
   {
      std::set<const clang::Type*> visited;
      materializeCompleteTypeImpl(loc, T, visited);
   }

   int64_t getSizeInBytes(QualType T) const
   {
      if(T.isNull() || T->isDependentType() || T->isIncompleteType())
      {
         return 0;
      }
      return _CI.getASTContext().getTypeSizeInChars(T).getQuantity();
   }

   int64_t getSizeInBytes(const SourceLocation& loc, QualType T) const
   {
      materializeCompleteType(loc, T);
      return getSizeInBytes(T);
   }

   QualType getChannelPayloadType(QualType T) const
   {
      if(T.isNull())
      {
         return QualType();
      }

      const auto* ty = T.getTypePtrOrNull();
      if(!ty)
      {
         return QualType();
      }

      if(ty->isPointerType() || ty->isReferenceType())
      {
         return getChannelPayloadType(ty->getPointeeType());
      }
      if(isa<ElaboratedType>(ty))
      {
         return getChannelPayloadType(ty->getAs<ElaboratedType>()->getNamedType());
      }
      if(isa<TypedefType>(ty) || ty->getTypeClass() == clang::Type::Typedef)
      {
         return getChannelPayloadType(ty->getAs<TypedefType>()->getDecl()->getUnderlyingType());
      }

      const auto* recordType = ty->getAs<RecordType>();
      if(!recordType)
      {
         return QualType();
      }

      const auto* specializationDecl = dyn_cast<ClassTemplateSpecializationDecl>(recordType->getDecl());
      if(!specializationDecl || !specializationDecl->getSpecializedTemplate())
      {
         return QualType();
      }

      const auto templateName = specializationDecl->getSpecializedTemplate()->getQualifiedNameAsString();
      if(templateName != "ac_channel" && templateName != "stream" && templateName != "hls::stream")
      {
         return QualType();
      }

      const auto& templateArgs = specializationDecl->getTemplateArgs();
      if(templateArgs.size() == 0 || templateArgs[0].getKind() != TemplateArgument::ArgKind::Type)
      {
         return QualType();
      }

      return templateArgs[0].getAsType();
   }

   int64_t getInterfaceTypeSizeInBytes(const SourceLocation& loc, QualType T) const
   {
      const auto payloadType = getChannelPayloadType(T);
      return getSizeInBytes(loc, payloadType.isNull() ? T : payloadType);
   }

   bool hasThisParameter(FunctionDecl* FD)
   {
      return FD->isCXXInstanceMember() && !isa<CXXConstructorDecl>(FD) && !isa<CXXDestructorDecl>(FD);
   }

   bool isUnsupportedInterface(FunctionDecl* FD)
   {
      return FD->isVariadic() ||
             llvm::any_of(FD->parameters(), [](const ParmVarDecl* D) { return D->isParameterPack(); });
   }

   std::string removeSpaces(std::string str)
   {
      // The default CentOS 7 system compiler is gcc 4.8.5, which ships an
      // incomplete version of <regex> in libstdc++. As such, the following
      // line of code will not compile with the system compiler or any other
      // compiler that relies on the default system libstdc++. When using
      // toolchains built with /opt/rh/devtoolset-9/ (gcc 9.3.1) or that can
      // provide their own c++ libs, this is no longer an issue.
#ifndef REWRITE_REGEX
      return std::regex_replace(str, std::regex(" ([<>&*])|([<>&*]) | $|^ "), "$1$2");
#else
      const char anchors[] = "[<>&*]";
      const char remove = ' ';

      size_t num_deleted = 0;
      for(int i = str.size() - 1; i > 0; i--)
      {
         char curr = str[i];
         char prev = str[i - 1];

         char curr_in_anchors = 0;
         char prev_in_anchors = 0;
         for(size_t j = 0; j < sizeof(anchors) - 1; j++)
         {
            curr_in_anchors |= (curr == anchors[j]);
            prev_in_anchors |= (prev == anchors[j]);
         }

         // "delete" the curr/prev char by shifting it to the end
         if(curr == remove && (i == str.size() - 1 || prev_in_anchors))
         {
            for(size_t k = i; k < str.size() - 1; k++)
            {
               str[k] = str[k + 1];
            }
            str[str.size() - 1] = curr;
            num_deleted++;
         }
         else if(prev == remove && (i == 1 || curr_in_anchors))
         {
            for(size_t k = i - 1; k < str.size() - 1; k++)
            {
               str[k] = str[k + 1];
            }
            str[str.size() - 1] = prev;
            num_deleted++;
         }
      }

      str.erase(str.end() - num_deleted, str.end());
      return str;
#endif
   }

   static bool IsScalarPartitionInterfaceMode(const std::string& ifaceMode)
   {
      return ifaceMode == "none" || ifaceMode == "ptrdefault" || ifaceMode == "handshake" || ifaceMode == "valid" ||
             ifaceMode == "ovalid" || ifaceMode == "acknowledge";
   }

   void AnalyzeParameterInterface(FunctionDecl* FD, const pragma_line_t& p)
   {
      if(isUnsupportedInterface(FD))
      {
         ReportError(p.loc, "HLS pragma not supported on variadic function declarations");
         return;
      }
      auto portName = p.attrs.find(key_loc_t("port", SourceLocation()));
      if(portName == p.attrs.end())
      {
         ReportError(p.loc, "Missing interface port attribute");
         return;
      }
      if(portName->second.find(',') != std::string::npos)
      {
         const auto& portList = portName->second;
         size_t start = 0;
         while(start <= portList.size())
         {
            const auto end = portList.find(',', start);
            const auto rawPort = portList.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const auto first = rawPort.find_first_not_of(" \t");
            if(first == std::string::npos)
            {
               ReportError(portName->first.loc, "Invalid interface port list");
               return;
            }
            const auto last = rawPort.find_last_not_of(" \t");
            const auto singlePort = rawPort.substr(first, last - first + 1);
            pragma_line_t singlePragma(p.PP, p.pragmaLoc, p.id, p.loc);
            singlePragma.attrs = p.attrs;
            singlePragma.axi_profile_attrs = p.axi_profile_attrs;
            singlePragma.attrs[key_loc_t("port", portName->first.loc)] = singlePort;
            AnalyzeParameterInterface(FD, singlePragma);
            if(end == std::string::npos)
            {
               break;
            }
            start = end + 1;
         }
         return;
      }
      ParmVarDecl* parmDecl = nullptr;
      size_t parmIndex = hasThisParameter(FD) ? 1 : 0; // Account for parameter this in CXX instance function signature
      for(auto par : FD->parameters())
      {
         if((parmDecl = dyn_cast<ParmVarDecl>(par)))
         {
            const auto parName =
                parmDecl->getNameAsString().empty() ? ("P" + std::to_string(parmIndex)) : parmDecl->getNameAsString();
            if(parName == portName->second)
            {
               break;
            }
         }
         ++parmIndex;
      }
      if(!parmDecl)
      {
         ReportError(portName->first.loc, "Unkown port name");
         return;
      }
      LLVM_DEBUG(dbgs() << "PORT: " << portName->second << "\n");
      const auto ifaceModeReq = p.attrs.find(key_loc_t("mode", SourceLocation()));
      if(ifaceModeReq == p.attrs.end())
      {
         ReportError(p.loc, "Missing interface mode attribute");
         return;
      }
      const auto ifaceBundle = p.attrs.find(key_loc_t("bundle", SourceLocation())) != p.attrs.end() ?
                                   p.attrs.find(key_loc_t("bundle", SourceLocation()))->second :
                                   portName->second;
      auto& func_attrs = GetFuncAttr(FD);

      auto& parm_attrs = func_attrs.ifaces.parameters[portName->second];
      parm_attrs.insert(*portName);
      parm_attrs[key_loc_t("index", SourceLocation())] = std::to_string(parmIndex);
      parm_attrs[key_loc_t("bundle", SourceLocation())] = ifaceBundle;
      parm_attrs[key_loc_t("source_restrict", SourceLocation())] =
          parmDecl->getType().isRestrictQualified() ? "1" : "0";
      parm_attrs[key_loc_t("extent_known", SourceLocation())] = "0";
      auto& bundle_attrs = func_attrs.ifaces.bundles[ifaceBundle];
      bundle_attrs[key_loc_t("name", SourceLocation())] = ifaceBundle;
      const auto burst_mode = p.attrs.find(key_loc_t("mode", SourceLocation()));
      const auto process_latency_attr = [&](const key_loc_t& attr_key, const std::string& attr_value) {
         if(burst_mode == p.attrs.end() || burst_mode->second != "m_axi")
         {
            return;
         }
         std::uint32_t value = 0;
         if(panda::utility::parse_axi_profile_decimal(attr_value, 0U, panda::utility::axi_latency_max, value) !=
            panda::utility::bounded_decimal_result::valid)
         {
            ReportError(attr_key.loc, "latency must be an ASCII decimal integer in [0,4294967295]");
            return;
         }
         const auto normalized = std::to_string(value);
         const auto previous = std::find_if(bundle_attrs.begin(), bundle_attrs.end(),
                                            [](const auto& entry) { return iequals(entry.first.id, "latency"); });
         if(previous != bundle_attrs.end())
         {
            if(previous->second != normalized)
            {
               ReportError(attr_key.loc, "Conflicting latency values in interface bundle '" + ifaceBundle + "'");
            }
            return;
         }
         bundle_attrs.emplace(key_loc_t("latency", attr_key.loc), normalized);
      };
      const auto process_profile_attr = [&](const key_loc_t& attr_key, const std::string& attr_value) {
         const auto source_attr = to_lower(attr_key.id);
         const std::string profile_attr =
             source_attr == "num_write_outstanding" ? "write_burst_outstanding" : source_attr;
         const bool write_profile = profile_attr == "write_burst_outstanding" || profile_attr == "write_fifo_depth";
         const bool outstanding_attr =
             profile_attr == "num_read_outstanding" || profile_attr == "write_burst_outstanding";
         if(burst_mode == p.attrs.end() || burst_mode->second != "m_axi")
         {
            const auto diagnostic = write_profile ?
                                        "AXI write profile attributes num_write_outstanding, write_burst_outstanding "
                                        "and write_fifo_depth are only valid for mode=m_axi" :
                                        "AXI read profile attributes num_read_outstanding and read_fifo_depth are only "
                                        "valid for mode=m_axi";
            ReportError(attr_key.loc, diagnostic);
            return;
         }
         std::uint32_t value = 0;
         const auto limit = outstanding_attr ? panda::utility::axi_outstanding_max : panda::utility::axi_fifo_depth_max;
         const auto minimum =
             outstanding_attr ? panda::utility::axi_outstanding_min : panda::utility::axi_fifo_depth_min;
         const auto parse_result = panda::utility::parse_axi_profile_decimal(attr_value, minimum, limit, value);
         if(parse_result == panda::utility::bounded_decimal_result::invalid_format)
         {
            ReportError(attr_key.loc, source_attr + " must be a decimal integer in its supported range");
            return;
         }
         const bool valid_value = parse_result == panda::utility::bounded_decimal_result::valid &&
                                  (outstanding_attr || panda::utility::is_axi_fifo_depth_valid(value));
         if(!valid_value)
         {
            ReportError(attr_key.loc,
                        source_attr + (outstanding_attr ? " must be an integer in [1,16]" :
                                                          " must be a power-of-two integer in [1,4096] beats"));
            return;
         }

         const auto normalized_value = std::to_string(value);
         const auto previous = std::find_if(bundle_attrs.begin(), bundle_attrs.end(), [&](const auto& entry) {
            return iequals(entry.first.id, profile_attr.c_str());
         });
         if(previous != bundle_attrs.end())
         {
            if(previous->second != normalized_value)
            {
               const auto diagnostic_attr = source_attr == "num_write_outstanding" ? source_attr : profile_attr;
               ReportError(attr_key.loc,
                           "Conflicting " + diagnostic_attr + " values in interface bundle '" + ifaceBundle + "'");
            }
            return;
         }
         bundle_attrs.emplace(key_loc_t(profile_attr, attr_key.loc), normalized_value);
      };
      for(auto& attr : p.attrs)
      {
         if(iequals(attr.first.id, "num_read_outstanding") || iequals(attr.first.id, "read_fifo_depth") ||
            iequals(attr.first.id, "num_write_outstanding") || iequals(attr.first.id, "write_burst_outstanding") ||
            iequals(attr.first.id, "write_fifo_depth") || iequals(attr.first.id, "latency"))
         {
            // These attributes are validated below from the occurrence-preserving list.
         }
         else if(iequals(attr.first.id, "register") || iequals(attr.first.id, "register_mode") ||
                 iequals(attr.first.id, "depth"))
         {
            auto it_res = bundle_attrs.emplace(key_loc_t(to_lower(attr.first.id), attr.first.loc), attr.second);
            if(!it_res.second && it_res.first->second != attr.second)
            {
               ReportDuplicate(attr.first.loc, it_res.first->first.loc,
                               "Mismatching duplicate interface attribute definition");
            }
         }
         else if(iequals(attr.first.id, "offset") || iequals(attr.first.id, "elem_count") ||
                 iequals(attr.first.id, "bank_allocation"))
         {
            parm_attrs.emplace(key_loc_t(to_lower(attr.first.id), attr.first.loc), attr.second);
         }
         else if(iequals(attr.first.id, "max_read_burst_length") || iequals(attr.first.id, "max_write_burst_length"))
         {
            const auto burst_attr = to_lower(attr.first.id);
            if(burst_mode == p.attrs.end() || burst_mode->second != "m_axi")
            {
               const auto mode_name = burst_mode == p.attrs.end() ? "<unspecified>" : burst_mode->second;
               Report(attr.first.loc, DiagnosticsEngine::Warning,
                      "Ignoring " + burst_attr + " for non-m_axi interface mode '" + mode_name + "'");
               continue;
            }
            std::uint32_t burst_length = 0;
            if(panda::utility::parse_axi_profile_decimal(attr.second, panda::utility::axi_burst_length_min,
                                                         panda::utility::axi_burst_length_max,
                                                         burst_length) != panda::utility::bounded_decimal_result::valid)
            {
               ReportError(attr.first.loc, "Maximum AXI burst length must be an integer in [1,256]");
               continue;
            }

            const auto normalized_burst_length = std::to_string(burst_length);
            const auto previous = std::find_if(bundle_attrs.begin(), bundle_attrs.end(), [&](const auto& entry) {
               return iequals(entry.first.id, burst_attr.c_str());
            });
            if(previous != bundle_attrs.end())
            {
               if(previous->second != normalized_burst_length)
               {
                  ReportError(attr.first.loc,
                              "Conflicting maximum AXI burst length values in interface bundle '" + ifaceBundle + "'");
               }
               continue;
            }
            bundle_attrs.emplace(key_loc_t(burst_attr, attr.first.loc), normalized_burst_length);
         }
      }
      for(const auto& attr : p.axi_profile_attrs)
      {
         if(iequals(attr.first.id, "latency"))
         {
            process_latency_attr(attr.first, attr.second);
         }
         else
         {
            process_profile_attr(attr.first, attr.second);
         }
      }

      const auto argType = parmDecl->getType();
      auto& ifaceMode = bundle_attrs[key_loc_t(to_lower(ifaceModeReq->first.id), ifaceModeReq->first.loc)];
      ifaceMode = ifaceModeReq->second;
      if(_ifMapper.find(ifaceMode) != _ifMapper.end())
      {
         ifaceMode = _ifMapper.at(ifaceMode);
         if(ifaceMode.empty())
         {
            ReportError(ifaceModeReq->first.loc, "Interface mode not supported.");
            return;
         }
      }
      auto& parmTypename = parm_attrs[key_loc_t("typename", SourceLocation())];
      auto& parmSizeInBytes = parm_attrs[key_loc_t("size_in_bytes", SourceLocation())];
      auto& parmOriginalTypename = parm_attrs[key_loc_t("original_typename", SourceLocation())];
      auto& parmIncludePaths = parm_attrs[key_loc_t("includes", SourceLocation())];

      const auto manageArray = [&](const ConstantArrayType* CA, bool setInterfaceType) {
         const auto apIntToString = [](const llvm::APInt& apInt) {
#if PANDA_LLVM_CLANG_MAJOR >= 13
            return toString(apInt, 10, false);
#else
            return apInt.toString(10, false);
#endif
         };

         auto OrigTotArraySize = CA->getSize();
         std::string OrigDimensions = apIntToString(OrigTotArraySize);
         std::string Dimensions;
         if(!setInterfaceType)
         {
            Dimensions = "[" + apIntToString(OrigTotArraySize) + "]";
         }
         while(CA->getElementType()->isConstantArrayType())
         {
            CA = cast<ConstantArrayType>(CA->getElementType());
            const auto n_el = CA->getSize();
            Dimensions += "[" + apIntToString(n_el) + "]";
            OrigDimensions += "," + apIntToString(n_el);
            OrigTotArraySize *= n_el;
         }
         if(setInterfaceType)
         {
            ifaceMode = "array";
            auto& array_size = parm_attrs[key_loc_t("elem_count", SourceLocation())];
            auto& array_dims = parm_attrs[key_loc_t("array_dims", SourceLocation())];
            array_size = apIntToString(OrigTotArraySize);
            array_dims = OrigDimensions;
            assert(array_size != "0");
         }
         const auto paramTypeRemTD = RemoveTypedef(CA->getElementType());
         parmTypename = GetTypeNameCanonical(paramTypeRemTD, _PP) + " *";
         parmOriginalTypename =
             GetTypeNameCanonical(CA->getElementType(), _PP) + (Dimensions == "" ? " *" : " (*)" + Dimensions);
         parmIncludePaths = getIncludePaths(paramTypeRemTD);
      };

      if(isa<DecayedType>(argType))
      {
         const auto DT = cast<DecayedType>(argType)->getOriginalType().IgnoreParens();
         if(isa<ConstantArrayType>(DT))
         {
            parm_attrs[key_loc_t("extent_known", SourceLocation())] = "1";
            parmSizeInBytes = std::to_string(getInterfaceTypeSizeInBytes(parmDecl->getLocation(), DT));
            const auto requestedIfaceMode = ifaceMode;
            const auto partitionedScalarIface = IsScalarPartitionInterfaceMode(requestedIfaceMode);
            manageArray(cast<ConstantArrayType>(DT), ifaceMode == "default" || partitionedScalarIface);
            if(partitionedScalarIface)
            {
               ifaceMode = requestedIfaceMode;
            }
         }
         else
         {
            const auto paramTypeRemTD = RemoveTypedef(argType);
            parmSizeInBytes = std::to_string(getInterfaceTypeSizeInBytes(parmDecl->getLocation(), paramTypeRemTD));
            parmTypename = GetTypeNameCanonical(paramTypeRemTD, _PP);
            parmOriginalTypename = GetTypeNameCanonical(argType, _PP);
            parmIncludePaths = getIncludePaths(argType);
         }
         if(ifaceMode != "default")
         {
            const auto partitionedScalarIface = IsScalarPartitionInterfaceMode(ifaceMode);
            if(ifaceMode != "handshake" && ifaceMode != "fifo" && ifaceMode != "array" && ifaceMode != "bus" &&
               ifaceMode != "m_axi" && ifaceMode != "axis" && !partitionedScalarIface)
            {
               ReportError(ifaceModeReq->first.loc, "Invalid HLS interface mode");
               return;
            }
         }
      }
      else if(argType->isPointerType() || argType->isReferenceType())
      {
         const auto ptdType = argType->getPointeeType().IgnoreParens();
         parmSizeInBytes = std::to_string(getInterfaceTypeSizeInBytes(parmDecl->getLocation(), ptdType));
         if(isa<ConstantArrayType>(ptdType))
         {
            if(argType->isReferenceType())
            {
               parm_attrs[key_loc_t("extent_known", SourceLocation())] = "1";
            }
            manageArray(cast<ConstantArrayType>(ptdType), false);
         }
         else
         {
            const auto suffix = argType->isPointerType() ? "*" : "&";
            const auto paramTypeRemTD = RemoveTypedef(ptdType);
            parmTypename = GetTypeNameCanonical(paramTypeRemTD, _PP) + suffix;
            parmOriginalTypename = GetTypeNameCanonical(argType, _PP);
            parmIncludePaths = getIncludePaths(ptdType);
         }
         const auto is_channel_if = parmTypename.find("ac_channel<") == 0 || parmTypename.find("stream<") == 0 ||
                                    parmTypename.find("hls::stream<") == 0;
         if(ifaceMode != "default")
         {
            if((ifaceMode != "ptrdefault" && ifaceMode != "none" && ifaceMode != "handshake" && ifaceMode != "valid" &&
                ifaceMode != "ovalid" && ifaceMode != "acknowledge" && ifaceMode != "fifo" && ifaceMode != "bus" &&
                ifaceMode != "m_axi" && ifaceMode != "axis") ||
               (is_channel_if && ifaceMode != "fifo" && ifaceMode != "axis"))
            {
               ReportError(ifaceModeReq->first.loc, "Invalid HLS interface mode");
               return;
            }
         }
         else
         {
            ifaceMode = is_channel_if ? "fifo" : "ptrdefault";
         }
      }
      else
      {
         const auto paramTypeRemTD = RemoveTypedef(argType);
         parmSizeInBytes = std::to_string(getInterfaceTypeSizeInBytes(parmDecl->getLocation(), paramTypeRemTD));
         parmTypename = GetTypeNameCanonical(paramTypeRemTD, _PP);
         parmOriginalTypename = GetTypeNameCanonical(argType, _PP);
         parmIncludePaths = getIncludePaths(argType);
         if(ifaceMode != "default")
         {
            if(ifaceMode != "default" && ifaceMode != "none" && ifaceMode != "handshake" && ifaceMode != "valid" &&
               ifaceMode != "ovalid" && ifaceMode != "acknowledge")
            {
               ReportError(ifaceModeReq->first.loc, "Invalid HLS interface mode");
               return;
            }
            if((argType->isBuiltinType() || argType->isEnumeralType()) && ifaceMode == "none")
            {
               ifaceMode = "default";
            }
         }
         else if(!argType->isBuiltinType() && !argType->isEnumeralType())
         {
            ifaceMode = "none";
         }
      }

      if(ifaceMode == "array" && parm_attrs.find(key_loc_t("elem_count", SourceLocation())) == parm_attrs.end())
      {
         ReportError(ifaceModeReq->first.loc, "HLS interface array element count missing");
         return;
      }

      parmTypename = removeSpaces(parmTypename);
      parmOriginalTypename = removeSpaces(parmOriginalTypename);
      if(parmOriginalTypename == "size_t")
      {
         parmIncludePaths = "stddef.h";
      }
      parmIncludePaths = removeSpaces(parmIncludePaths);

      LLVM_DEBUG(dbgs() << " MODE: " << ifaceMode << "\n");
      LLVM_DEBUG(dbgs() << " TYPE: " << parmTypename << "\n");
      LLVM_DEBUG(dbgs() << " ORIG: " << parmOriginalTypename << "\n");
      LLVM_DEBUG(dbgs() << " INCL: " << parmIncludePaths << "\n");
   }

 public:
   InterfaceHLSPragmaHandler(CompilerInstance& CI, PrintingPolicy& pp, int ParseAction,
                             std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(CI.getASTContext(), pp, func_attributes),
         HLSPragmaParser(),
         _CI(CI),
         _SM(CI.getASTContext().getSourceManager()),
         _parseAction(ParseAction)
   {
   }

   ~InterfaceHLSPragmaHandler() = default;

   void operator()(FunctionDecl* FD, const pragma_line_t& p) override
   {
      if(_parseAction & ParseAction_Analyze)
      {
         AnalyzeParameterInterface(FD, p);
         GetFuncAttr(FD).attrs.emplace(key_loc_t("inline", p.loc), "off");
      }

      if(_parseAction & ParseAction_Optimize)
      {
         // Try to avoid inlining on interfaced functions
         if(!FD->hasAttr<NoInlineAttr>())
         {
            FD->addAttr(NoInlineAttr::CreateImplicit(FD->getASTContext()));
            FD->dropAttr<AlwaysInlineAttr>();
         }
      }
   }

   void finalize(FunctionDecl* FD) override
   {
      if(_parseAction & ParseAction_Analyze)
      {
         if(isUnsupportedInterface(FD))
         {
            LLVM_DEBUG(dbgs() << " Skip variadic arguments or unexpandend parameter pack tempalte declaration\n");
            return;
         }
         auto& func_ifaces = GetFuncAttr(FD).ifaces;
         size_t idx = 0;
         // Prepend this pointer parameter to CXX class member declarations
         if(func_ifaces.parameters.find(THIS_PARAM_NAME) == func_ifaces.parameters.end() && hasThisParameter(FD))
         {
            LLVM_DEBUG(dbgs() << "PORT: " THIS_PARAM_NAME "\n");
            assert(isa<CXXMethodDecl>(FD) && "Expected CXX method declaration");
            assert(func_ifaces.bundles.find(THIS_PARAM_NAME) == func_ifaces.bundles.end() &&
                   "Expected no bundle for 'this'");

            auto& this_param = func_ifaces.parameters[THIS_PARAM_NAME];
            auto& this_iface = func_ifaces.bundles[THIS_PARAM_NAME];
            this_param[key_loc_t("port", SourceLocation())] = THIS_PARAM_NAME;
            this_param[key_loc_t("bundle", SourceLocation())] = THIS_PARAM_NAME;
            this_param[key_loc_t("index", SourceLocation())] = "0";
            const auto thisType =
#if PANDA_LLVM_CLANG_MAJOR >= 8
                dyn_cast<CXXMethodDecl>(FD)->getThisType();
#else
                dyn_cast<CXXMethodDecl>(FD)->getThisType(_CI.getASTContext());
#endif
            const auto ptdType = thisType->getPointeeType().IgnoreParens();
            const auto paramTypeRemTD = RemoveTypedef(ptdType);
            this_param[key_loc_t("size_in_bytes", SourceLocation())] =
                std::to_string(getSizeInBytes(FD->getLocation(), ptdType));
            this_param[key_loc_t("typename", SourceLocation())] = GetTypeNameCanonical(paramTypeRemTD, _PP) + "*";
            this_param[key_loc_t("original_typename", SourceLocation())] = GetTypeNameCanonical(thisType, _PP);
            this_param[key_loc_t("includes", SourceLocation())] = getIncludePaths(ptdType);

            this_iface[key_loc_t("name", SourceLocation())] = THIS_PARAM_NAME;
            this_iface[key_loc_t("mode", SourceLocation())] = "default";
            LLVM_DEBUG(dbgs() << " MODE: default\n");
            LLVM_DEBUG(dbgs() << " TYPE: " << this_param[key_loc_t("typename", SourceLocation())] << "\n");
            LLVM_DEBUG(dbgs() << " ORIG: " << this_param[key_loc_t("original_typename", SourceLocation())] << "\n");
            LLVM_DEBUG(dbgs() << " INCL: " << this_param[key_loc_t("includes", SourceLocation())] << "\n");
            ++idx;
         }
         for(auto par : FD->parameters())
         {
            ParmVarDecl* pdecl;
            if((pdecl = dyn_cast<ParmVarDecl>(par)))
            {
               const auto parName =
                   pdecl->getNameAsString().empty() ? ("P" + std::to_string(idx)) : pdecl->getNameAsString();

               if(func_ifaces.parameters.find(parName) == func_ifaces.parameters.end())
               {
                  pragma_line_t default_iface(nullptr, SourceLocation(), "interface", SourceLocation());
                  default_iface.attrs[key_loc_t("port", SourceLocation())] = parName;
                  default_iface.attrs[key_loc_t("mode", SourceLocation())] = "default";
                  AnalyzeParameterInterface(FD, default_iface);
               }
            }
            ++idx;
         }
      }
   }
   static const char* PragmaKeyword;
};
const std::map<std::string, std::string> InterfaceHLSPragmaHandler::_ifMapper = {
    {"ap_fifo", "fifo"},       {"ap_none", "none"},    {"ap_vld", "valid"},    {"ap_ovld", "ovalid"},
    {"ap_ack", "acknowledge"}, {"ap_hs", "handshake"}, {"ap_memory", "array"}, {"bram", ""}};
const char* InterfaceHLSPragmaHandler::PragmaKeyword = "interface";

class ArrayPartitionHLSPragmaHandler : public HLSPragmaAnalyzer, public HLSPragmaParser
{
   const std::string csroa_partition_func = "__bambu_csroa_partition__";

   bool assignOrReportError(Token& lhs, const Token& rhs, const char* errorMessage)
   {
      if(lhs.is(tok::unknown))
      {
         lhs = rhs;
         return true;
      }
      ReportError(rhs.getLocation(), errorMessage);
      return false;
   }

   bool expect(const Token& tok, tok::TokenKind kind, const char* errorMessage)
   {
      if(tok.is(kind))
      {
         return true;
      }
      ReportError(tok.getLocation(), errorMessage);
      return false;
   }

   bool parseQualifiedIdentifier(Preprocessor& PP, Token& tok, SmallVectorImpl<Token>& valueTokens,
                                 const char* firstTokenErrorMessage)
   {
      if(!tok.isOneOf(tok::identifier, tok::raw_identifier))
      {
         ReportError(tok.getLocation(), firstTokenErrorMessage);
         return false;
      }

      valueTokens.push_back(tok);
      for(;;)
      {
         PP.Lex(tok);
         if(!tok.is(tok::coloncolon))
         {
            return true;
         }

         valueTokens.push_back(tok);
         PP.Lex(tok);
         if(!tok.isOneOf(tok::identifier, tok::raw_identifier))
         {
            ReportError(tok.getLocation(), "Expect an identifier after `::` in `variable=` option");
            return false;
         }

         valueTokens.push_back(tok);
      }
   }

 public:
   ArrayPartitionHLSPragmaHandler(ASTContext& ctx, PrintingPolicy& pp,
                                  std::map<std::string, func_attr_t>& func_attributes)
       : HLSPragmaAnalyzer(ctx, pp, func_attributes), HLSPragmaParser()
   {
   }

   ~ArrayPartitionHLSPragmaHandler() = default;

   bool HandlePragma(Preprocessor& PP,
#if PANDA_LLVM_CLANG_MAJOR >= 9
                     PragmaIntroducer
#else
                     PragmaIntroducerKind
#endif
                         Introducer,
                     Token& PragmaTok, Token& ArrayPartitionTok) override
   {
      Token tok;
      Token factorTok;
      Token dimTok;
      Token typeTok;
      SmallVector<Token, 8> varToks;

      tok.startToken();
      factorTok.startToken();
      dimTok.startToken();
      typeTok.startToken();

      PP.Lex(tok);
      while(tok.isNot(tok::eod))
      {
         const auto id = PP.getSpelling(tok);
         if(iequals(id, "factor"))
         {
            PP.Lex(tok);
            if(!expect(tok, tok::equal, "Expect an equal after `factor` option"))
            {
               return false;
            }

            PP.Lex(tok);
            if(!expect(tok, tok::numeric_constant, "Expect a numeric constant after `factor=`"))
            {
               return false;
            }

            if(!assignOrReportError(factorTok, tok, "Already defined the `factor` option"))
            {
               return false;
            }

            PP.Lex(tok);
            continue;
         }
         else if(iequals(id, "dim"))
         {
            PP.Lex(tok);
            if(!expect(tok, tok::equal, "Expect an equal after `dim` option"))
            {
               return false;
            }

            PP.Lex(tok);
            if(!expect(tok, tok::numeric_constant, "Expect a numeric constant after `dim=` option"))
            {
               return false;
            }

            if(!assignOrReportError(dimTok, tok, "Already defined the `dim` option"))
            {
               return false;
            }

            PP.Lex(tok);
            continue;
         }
         else if(iequals(id, "type"))
         {
            PP.Lex(tok);
            if(!expect(tok, tok::equal, "Expect an equal after `type` option"))
            {
               return false;
            }

            PP.Lex(tok);
            if(!expect(tok, tok::identifier, "Expect cyclic/complete/block after `type=` option"))
            {
               return false;
            }

            if(!assignOrReportError(typeTok, tok, "Already defined the `type` option"))
            {
               return false;
            }

            PP.Lex(tok);
            continue;
         }
         else if(iequals(id, "complete") || iequals(id, "block") || iequals(id, "cyclic"))
         {
            if(!assignOrReportError(typeTok, tok, "Already defined the `type` option"))
            {
               return false;
            }

            PP.Lex(tok);
            continue;
         }
         else if(iequals(id, "variable"))
         {
            PP.Lex(tok);
            if(!expect(tok, tok::equal, "Expect an equal after variable="))
            {
               return false;
            }

            PP.Lex(tok);
            if(!varToks.empty())
            {
               ReportError(tok.getLocation(), "Already defined the `variable` option");
               return false;
            }

            if(!parseQualifiedIdentifier(PP, tok, varToks, "Expect an identifier after `variable=` option"))
            {
               return false;
            }

            continue;
         }
         else
         {
            ReportError(tok.getLocation(), "Unexpected token");
            return false;
         }
      }

      if(varToks.empty())
      {
         ReportError(tok.getLocation(), "Array partition pragma without a reference to a `variable` option");
         return false;
      }

      // If no type is specified, the default is complete
      if(typeTok.is(tok::unknown))
      {
         typeTok.setKind(tok::identifier);
         typeTok.setIdentifierInfo(PP.getIdentifierInfo("complete"));
      }

      const auto getTokenSpelling = [&PP](const Token& t) -> std::string {
         if(t.is(tok::identifier) && t.getIdentifierInfo())
         {
            return t.getIdentifierInfo()->getName().str();
         }
         return PP.getSpelling(t);
      };

      // If the type of the partitioning is "block" or "cyclic", a factor should be present
      const auto typeStr = getTokenSpelling(typeTok);
      if(factorTok.is(tok::unknown) && !iequals(typeStr, "complete"))
      {
         ReportError(tok.getLocation(), "Array partition pragma without a `factor` option");
         return false;
      }

      // If the dimension is not specified, the default is to partition the first dimension
      if(dimTok.is(tok::unknown))
      {
         dimTok.setKind(tok::numeric_constant);
         dimTok.setLength(1);
         dimTok.setLiteralData("1");
      }

      Token injectedTypeTok;
      injectedTypeTok.startToken();
      injectedTypeTok.setKind(tok::numeric_constant);
      injectedTypeTok.setLength(1);
      if(iequals(typeStr, "complete"))
      {
         injectedTypeTok.setLiteralData("0");
      }
      else if(iequals(typeStr, "block"))
      {
         injectedTypeTok.setLiteralData("1");
      }
      else if(iequals(typeStr, "cyclic"))
      {
         injectedTypeTok.setLiteralData("2");
      }
      else
      {
         ReportError(tok.getLocation(), "Expected a type of array partition (complete/block/cyclic)");
         return false;
      }

      Token injectedFactorTok;
      if(factorTok.is(tok::unknown))
      {
         injectedFactorTok.startToken();
         injectedFactorTok.setKind(tok::numeric_constant);
         injectedFactorTok.setLength(1);
         injectedFactorTok.setLiteralData("0");
      }
      else
      {
         injectedFactorTok = factorTok;
      }

      Token funcNameTok;
      funcNameTok.startToken();
      funcNameTok.setKind(tok::identifier);
      funcNameTok.setIdentifierInfo(PP.getIdentifierInfo(csroa_partition_func));

      Token commaTok;
      commaTok.startToken();
      commaTok.setKind(tok::comma);

      Token lParTok;
      lParTok.startToken();
      lParTok.setKind(tok::l_paren);

      Token rParTok;
      rParTok.startToken();
      rParTok.setKind(tok::r_paren);

      Token semiTok;
      semiTok.startToken();
      semiTok.setKind(tok::semi);

      llvm::SmallVector<Token, 18> Toks;
      Toks.push_back(funcNameTok);
      Toks.push_back(lParTok);
      Toks.append(varToks.begin(), varToks.end());
      Toks.push_back(commaTok);
      Toks.push_back(injectedTypeTok);
      Toks.push_back(commaTok);
      Toks.push_back(injectedFactorTok);
      Toks.push_back(commaTok);
      Toks.push_back(dimTok);
      Toks.push_back(rParTok);
      Toks.push_back(semiTok);

      for(Token& currentTok : Toks)
      {
#if PANDA_LLVM_CLANG_MAJOR >= 9
         currentTok.setFlag(Token::IsReinjected);
#endif
      }

      auto Buffer = make_unique<Token[]>(Toks.size());
      std::copy(Toks.begin(), Toks.end(), Buffer.get());

      PP.EnterTokenStream(std::move(Buffer), Toks.size(), true
#if PANDA_LLVM_CLANG_MAJOR >= 9
                          ,
                          /*IsReinject=*/false
#endif
      );

      LLVM_DEBUG({
         dbgs() << "ARRAY PARTITION\n";
         dbgs() << "  VAR     ";
         for(const auto& varTok : varToks)
         {
            dbgs() << getTokenSpelling(varTok);
         }
         dbgs() << "\n";
      });
      LLVM_DEBUG(dbgs() << "  TYPE    " << typeStr << "\n");
      LLVM_DEBUG(dbgs() << "  FACTOR  " << getTokenSpelling(injectedFactorTok) << "\n");
      LLVM_DEBUG(dbgs() << "  DIM     " << PP.getSpelling(dimTok) << "\n\n");

      return true;
   }

   static const char* PragmaKeyword;
};
const char* ArrayPartitionHLSPragmaHandler::PragmaKeyword = "array_partition";

/// Collects the copy and move constructors and assignments generated by the compiler (implicit and defined, i.e. not
/// trivial) of the classes with an array member: CodeGen copies such a member with an element-wise loop. They are
/// marked in architecture.xml (implicit_copy="1"), so that the CSROA plugin can tell their copy loops from the ones
/// the user wrote (ImplicitCopyLoopMarkPass) and unroll them when they are small.
class ImplicitCopyCollector : public RecursiveASTVisitor<ImplicitCopyCollector>
{
   MangleContext* _MC;
   /// symbol -> qualified name
   std::map<std::string, std::string>& _members;

   static bool hasArrayMember(const CXXRecordDecl* RD)
   {
      for(const auto* field : RD->fields())
      {
         if(field->getType()->isConstantArrayType())
         {
            return true;
         }
      }
      return false;
   }

 public:
   ImplicitCopyCollector(MangleContext* MC, std::map<std::string, std::string>& members) : _MC(MC), _members(members)
   {
   }

   bool shouldVisitTemplateInstantiations() const
   {
      return true;
   }

   bool shouldVisitImplicitCode() const
   {
      return true;
   }

   bool VisitCXXMethodDecl(CXXMethodDecl* MD)
   {
      if(!MD->isImplicit() || MD->isDeleted() || MD->isTrivial() || !MD->doesThisDeclarationHaveABody() ||
         MD->isDependentContext() || !hasArrayMember(MD->getParent()))
      {
         return true;
      }
      if(auto* CD = dyn_cast<CXXConstructorDecl>(MD))
      {
         if(CD->isCopyOrMoveConstructor())
         {
            // The complete and the base object constructors: either may hold the body.
            for(const auto type : {CXXCtorType::Ctor_Complete, CXXCtorType::Ctor_Base})
            {
               std::string symbol;
               raw_string_ostream ss(symbol);
#if PANDA_LLVM_CLANG_MAJOR > 10
               _MC->mangleName(GlobalDecl(CD, type), ss);
#else
               _MC->mangleCXXCtor(CD, type, ss);
#endif
               ss.flush();
               _members.emplace(symbol, MD->getQualifiedNameAsString());
            }
         }
      }
      else if(MD->isCopyAssignmentOperator() || MD->isMoveAssignmentOperator())
      {
         _members.emplace(MangledName(_MC, MD), MD->getQualifiedNameAsString());
      }
      return true;
   }
};

/// Collects the local variables assigned after their initialization (p = q), for RecordWalkChecker.
class AssignedVarCollector : public RecursiveASTVisitor<AssignedVarCollector>
{
 public:
   std::set<const VarDecl*> assigned;

   bool shouldVisitTemplateInstantiations() const
   {
      return true;
   }

   bool VisitBinaryOperator(clang::BinaryOperator* E)
   {
      if(E->getOpcode() == BO_Assign)
      {
         if(const auto DRE = dyn_cast<DeclRefExpr>(E->getLHS()->IgnoreParenImpCasts()))
         {
            if(const auto VD = dyn_cast<VarDecl>(DRE->getDecl()))
            {
               assigned.insert(VD);
            }
         }
      }
      return true;
   }
};

/// Warns about pointer arithmetic on a record through a pointer to a type larger than a byte: ((int*)&s)[i] walks the
/// object word by word, which C and C++ leave undefined past the first member (only a character type may walk the
/// bytes of an object). bambu assumes the code has no undefined behavior: the CSROA plugin may split a static record
/// into one object per field, and such a walk would then read past the field it starts in. LLVM IR cannot tell the
/// walk from an index of the first field, so the warning is given on the source. It is given only for a record of
/// more than one member (fields and bases) whose first leaf member is an array, the shape such a split can cut: a
/// record that starts with a scalar, or a union, is not split that way.
///
/// The converted pointer is followed from the conversion, explicit or, in C, implicit from a void pointer
/// (int *p = (void *)&s), to the walk, either where the conversion is or through a local variable that keeps it,
/// and into the functions it is passed to, whose parameter is checked the same way. Where it cannot be followed, the
/// pointer stored in a global, a member or an aggregate, returned, or passed to a function without a body, the warning
/// is given there.
class RecordWalkChecker : public RecursiveASTVisitor<RecordWalkChecker>
{
   ASTContext& _ctx;
   DiagnosticsEngine& _D;
   /// The source locations already reported: one warning per location, also for the instantiations of a template.
   std::set<unsigned> _reported;
   /// The local variables assigned after their initialization: the pointer they hold may not be the converted one.
   const std::set<const VarDecl*>& _assigned;

   /// The record type a pointer expression points to (an array of records decays to a pointer to its first one).
   static QualType pointee(const Expr* E)
   {
      const auto T = E->IgnoreParens()->getType();
      return T->isPointerType() ? T->getPointeeType() : QualType();
   }

   /// E without its parentheses and the implicit read of a variable or change of qualifiers: the same pointer.
   static const Expr* samePointer(const Expr* E)
   {
      for(;;)
      {
         E = E->IgnoreParens();
         const auto ICE = dyn_cast<ImplicitCastExpr>(E);
         if(!ICE || (ICE->getCastKind() != CK_LValueToRValue && ICE->getCastKind() != CK_NoOp))
         {
            return E;
         }
         E = ICE->getSubExpr();
      }
   }

   /// True when the first leaf member of RD, its first base or field, down through records, is an array: a pointer
   /// to RD taken as a pointer to an element indexes that array, which is what a split of RD by field would cut.
   /// Unions are not split, nor a record that starts with a scalar.
   static bool startsWithArray(const RecordDecl* RD)
   {
      for(unsigned depth = 0; RD && !RD->isUnion() && depth < 32; ++depth)
      {
         const auto CXXRD = dyn_cast<CXXRecordDecl>(RD);
         QualType first;
         if(CXXRD && CXXRD->getNumBases() != 0)
         {
            first = CXXRD->bases_begin()->getType();
         }
         else if(RD->field_begin() != RD->field_end())
         {
            first = RD->field_begin()->getType();
         }
         else
         {
            return false;
         }
         if(first->isConstantArrayType())
         {
            return true;
         }
         const auto RT = first->getAs<RecordType>();
         RD = RT ? RT->getDecl()->getDefinition() : nullptr;
      }
      return false;
   }

   /// The number of members of RD, its fields and its bases.
   static size_t members(const RecordDecl* RD)
   {
      size_t n = static_cast<size_t>(std::distance(RD->field_begin(), RD->field_end()));
      if(const auto CXXRD = dyn_cast<CXXRecordDecl>(RD))
      {
         n += CXXRD->getNumBases();
      }
      return n;
   }

   /// True when T is a pointer through which an index moves by more than a byte, and not over whole records.
   bool walksWords(QualType T) const
   {
      if(!T->isPointerType())
      {
         return false;
      }
      const auto element = T->getPointeeType();
      // A cast to another record type, a base to derived cast in particular, still moves over whole objects: an
      // index of static_cast<D *>(b) steps over Ds, as on an array of them.
      return !(element->isDependentType() || element->isVoidType() || element->isFunctionType() ||
               element->isIncompleteType() || element->isRecordType() || _ctx.getTypeSizeInChars(element).isOne());
   }

   /// E when it converts a pointer to a record of more than one member, that starts with an array, into a pointer to
   /// a type larger than a byte: an explicit cast or, in C, the implicit conversion of a void pointer, through which
   /// (void *)&s is converted too. record is set to the record type.
   const CastExpr* recordCast(const Expr* E, QualType& record) const
   {
      const auto CE = dyn_cast<CastExpr>(E->IgnoreParens());
      if(!CE || (isa<ImplicitCastExpr>(CE) && CE->getCastKind() != CK_BitCast) || !walksWords(CE->getType()))
      {
         return nullptr;
      }
      // The pointer converted, through the conversions to a void pointer.
      const Expr* converted = CE->getSubExpr()->IgnoreParens();
      while(const auto inner = dyn_cast<CastExpr>(converted))
      {
         if(!inner->getType()->isVoidPointerType())
         {
            break;
         }
         converted = inner->getSubExpr()->IgnoreParens();
      }
      const auto from = pointee(converted);
      if(from.isNull() || from->isDependentType())
      {
         return nullptr;
      }
      // A cast that only adds or drops qualifiers, (const struct S *)a, still points to records: an index moves over
      // whole records, as on the original pointer.
      if(_ctx.hasSameUnqualifiedType(CE->getType()->getPointeeType(), from))
      {
         return nullptr;
      }
      const auto RT = from->getAs<RecordType>();
      const auto RD = RT ? RT->getDecl()->getDefinition() : nullptr;
      if(!RD || members(RD) < 2 || !startsWithArray(RD))
      {
         return nullptr;
      }
      record = from;
      return CE;
   }

   /// The local variable E names, when it keeps the pointer it is initialized with.
   const VarDecl* keptLocal(const Expr* E) const
   {
      const auto DRE = dyn_cast<DeclRefExpr>(samePointer(E));
      const auto VD = DRE ? dyn_cast<VarDecl>(DRE->getDecl()) : nullptr;
      return VD && VD->hasLocalStorage() && !isa<ParmVarDecl>(VD) && VD->getInit() && !_assigned.count(VD) ? VD :
                                                                                                             nullptr;
   }

   /// The conversion a pointer comes from: the expression itself, or the initializer of the local variable it names.
   const CastExpr* walkOrigin(const Expr* E, QualType& record) const
   {
      E = samePointer(E);
      if(const auto CE = recordCast(E, record))
      {
         return CE;
      }
      const auto VD = keptLocal(E);
      return VD ? recordCast(samePointer(VD->getInit()), record) : nullptr;
   }

   /// True when E is the parameter P, or a local variable that keeps it.
   bool isParam(const Expr* E, const ParmVarDecl* P) const
   {
      const auto DRE = dyn_cast<DeclRefExpr>(samePointer(E));
      if(DRE && DRE->getDecl() == P)
      {
         return true;
      }
      const auto VD = keptLocal(E);
      const auto init = VD ? dyn_cast<DeclRefExpr>(samePointer(VD->getInit())) : nullptr;
      return init && init->getDecl() == P;
   }

   static bool isZero(const Expr* E)
   {
      const auto IL = dyn_cast<IntegerLiteral>(E->IgnoreParenImpCasts());
      return IL && IL->getValue() == 0;
   }

   /// How a function uses a parameter: Walked when it indexes or moves it (itself or through the functions it passes
   /// it to), Escapes when it lets it go where it is not followed (stored, returned, passed to a function without a
   /// body or through a function pointer).
   enum class WalkKind
   {
      None,
      Walked,
      Escapes
   };

   /// The functions and parameters already looked at, so that a recursion ends.
   using Visited = std::set<std::pair<const FunctionDecl*, unsigned>>;

   /// The parameter of the callee that argument i of a call is bound to, or -1: the arguments of a call to a member
   /// operator start with the object, which is not a parameter.
   static int paramIndex(const Expr* call, const FunctionDecl* callee, unsigned i)
   {
      if(isa<CXXOperatorCallExpr>(call))
      {
         const auto MD = dyn_cast<CXXMethodDecl>(callee);
         if(MD && !MD->isStatic())
         {
            return i == 0 ? -1 : static_cast<int>(i) - 1;
         }
      }
      return static_cast<int>(i);
   }

   /// True when an assignment to E stores to memory that is not followed: anything but a local variable. A reference,
   /// as a parameter const int*& o or a local const int*& r = q, stores to the variable it refers to.
   static bool storesAway(const Expr* E)
   {
      const auto DRE = dyn_cast<DeclRefExpr>(samePointer(E));
      const auto VD = DRE ? dyn_cast<VarDecl>(DRE->getDecl()) : nullptr;
      return !VD || VD->hasGlobalStorage() || VD->getType()->isReferenceType();
   }

   /// Finds what a function does with parameter P: an index, an offset or an increment (a walk), or a use that lets it
   /// go where it is not followed, in the body, the member initializers of a constructor, or a function P is passed
   /// to, down to a few calls.
   class ParamWalkFinder : public RecursiveASTVisitor<ParamWalkFinder>
   {
      const RecordWalkChecker& _checker;
      const ParmVarDecl* _param;
      Visited& _visited;
      const unsigned _depth;

      bool done() const
      {
         return kind == WalkKind::Walked;
      }

      void note(WalkKind k)
      {
         if(k == WalkKind::Walked || (k == WalkKind::Escapes && kind == WalkKind::None))
         {
            kind = k;
         }
      }

    public:
      WalkKind kind = WalkKind::None;

      ParamWalkFinder(const RecordWalkChecker& checker, const ParmVarDecl* param, Visited& visited, unsigned depth)
          : _checker(checker), _param(param), _visited(visited), _depth(depth)
      {
      }

      bool shouldVisitTemplateInstantiations() const
      {
         return true;
      }

      bool VisitArraySubscriptExpr(ArraySubscriptExpr* E)
      {
         if(_checker.isParam(E->getBase(), _param) && !isZero(E->getIdx()))
         {
            note(WalkKind::Walked);
         }
         return !done();
      }

      bool VisitBinaryOperator(clang::BinaryOperator* E)
      {
         const auto op = E->getOpcode();
         if(op == BO_Assign)
         {
            if(_checker.isParam(E->getRHS(), _param) && storesAway(E->getLHS()))
            {
               note(WalkKind::Escapes);
            }
         }
         else if(op == BO_Add || op == BO_Sub || op == BO_AddAssign || op == BO_SubAssign)
         {
            const auto lhs_pointer = E->getLHS()->getType()->isPointerType();
            const auto pointer = lhs_pointer ? E->getLHS() : E->getRHS();
            const auto offset = lhs_pointer ? E->getRHS() : E->getLHS();
            if(pointer->getType()->isPointerType() && offset->getType()->isIntegralOrUnscopedEnumerationType() &&
               _checker.isParam(pointer, _param) && !isZero(offset))
            {
               note(WalkKind::Walked);
            }
         }
         return !done();
      }

      bool VisitUnaryOperator(clang::UnaryOperator* E)
      {
         if(E->isIncrementDecrementOp() && _checker.isParam(E->getSubExpr(), _param))
         {
            note(WalkKind::Walked);
         }
         return !done();
      }

      bool VisitCallExpr(CallExpr* E)
      {
         // A call of a template that depends on its arguments has no callee yet: its instantiations are visited.
         if(E->isInstantiationDependent())
         {
            return !done();
         }
         const auto callee = E->getDirectCallee();
         for(unsigned i = 0; !done() && i < E->getNumArgs(); ++i)
         {
            if(_checker.isParam(E->getArg(i), _param))
            {
               note(_checker.passedTo(E, callee, i, _visited, _depth + 1));
            }
         }
         return !done();
      }

      bool VisitCXXConstructExpr(CXXConstructExpr* E)
      {
         for(unsigned i = 0; !done() && i < E->getNumArgs(); ++i)
         {
            if(_checker.isParam(E->getArg(i), _param))
            {
               note(_checker.passedTo(E, E->getConstructor(), i, _visited, _depth + 1));
            }
         }
         return !done();
      }

      bool VisitReturnStmt(ReturnStmt* S)
      {
         if(S->getRetValue() && _checker.isParam(S->getRetValue(), _param))
         {
            note(WalkKind::Escapes);
         }
         return !done();
      }

      bool VisitVarDecl(VarDecl* VD)
      {
         if(VD->hasGlobalStorage() && VD->getInit() && _checker.isParam(VD->getInit(), _param))
         {
            note(WalkKind::Escapes);
         }
         return !done();
      }

      bool VisitInitListExpr(InitListExpr* E)
      {
         for(const auto init : E->inits())
         {
            if(init && _checker.isParam(init, _param))
            {
               note(WalkKind::Escapes);
            }
         }
         return !done();
      }

      bool TraverseConstructorInitializer(CXXCtorInitializer* init)
      {
         if(init->isMemberInitializer() && init->getInit() && _checker.isParam(init->getInit(), _param))
         {
            note(WalkKind::Escapes);
         }
         return RecursiveASTVisitor<ParamWalkFinder>::TraverseConstructorInitializer(init);
      }
   };

   /// What becomes of a pointer passed as argument i of call to callee (nullptr through a function pointer).
   WalkKind passedTo(const Expr* call, const FunctionDecl* callee, unsigned i, Visited& visited, unsigned depth) const
   {
      if(callee == nullptr)
      {
         return WalkKind::Escapes;
      }
      const int p = paramIndex(call, callee, i);
      if(p < 0 || static_cast<unsigned>(p) >= callee->getNumParams())
      {
         // The object of a member operator, or a variadic argument, as printf("%p", p) prints it: no parameter.
         return WalkKind::None;
      }
      return walksParam(callee, static_cast<unsigned>(p), visited, depth);
   }

   /// What parameter i of F does with the pointer it receives.
   WalkKind walksParam(const FunctionDecl* F, unsigned i, Visited& visited, unsigned depth) const
   {
      const FunctionDecl* def = nullptr;
      if(!F->hasBody(def) || def == nullptr)
      {
         return walksWords(F->getParamDecl(i)->getType()) ? WalkKind::Escapes : WalkKind::None;
      }
      if(depth > 8 || i >= def->getNumParams() || !visited.insert(std::make_pair(def, i)).second ||
         _assigned.count(def->getParamDecl(i)))
      {
         return WalkKind::None;
      }
      ParamWalkFinder finder(*this, def->getParamDecl(i), visited, depth);
      finder.TraverseDecl(const_cast<FunctionDecl*>(def));
      return finder.kind;
   }

   void report(const Expr* use, const CastExpr* CE, const std::string& message)
   {
      const auto loc = use->getExprLoc();
      if(_ctx.getSourceManager().isInSystemHeader(loc) || !_reported.insert(loc.getRawEncoding()).second)
      {
         return;
      }
      Report(_D, loc, DiagnosticsEngine::Warning,
             message + " is undefined behavior past its first member: bambu assumes it does not happen, and its "
                       "optimizations of static objects may change the result (bambu --extra-cc-options=\"-mllvm "
                       "-panda-static-field-split=0\" keeps static records whole)");
      Report(_D, CE->getExprLoc(), DiagnosticsEngine::Note, "pointer converted here");
   }

   /// Warns about a walk through a converted pointer, here or in the function named by where (" in 'f'").
   void warn(const Expr* use, const CastExpr* CE, QualType record, const std::string& where)
   {
      report(use, CE,
             "pointer arithmetic on '" + record.getAsString() + "' through '" + CE->getType().getAsString() + "'" +
                 where);
   }

   /// Warns where a converted pointer goes where it is no longer followed: how says what happens to it.
   void escapes(const Expr* E, const std::string& how)
   {
      QualType record;
      if(const auto CE = walkOrigin(E, record))
      {
         report(E, CE,
                "a pointer to '" + record.getAsString() + "' converted to '" + CE->getType().getAsString() + "' is " +
                    how + ", where bambu does not follow it: pointer arithmetic through it");
      }
   }

   /// Warns about the converted pointers among the arguments of a call to callee (nullptr through a function
   /// pointer).
   void checkArguments(const Expr* call, const FunctionDecl* callee, const Expr* const* args, unsigned n)
   {
      for(unsigned i = 0; i < n; ++i)
      {
         QualType record;
         if(!walkOrigin(args[i], record))
         {
            continue;
         }
         Visited visited;
         const auto kind = passedTo(call, callee, i, visited, 0);
         if(kind == WalkKind::Walked)
         {
            QualType r;
            warn(args[i], walkOrigin(args[i], r), r, " in '" + callee->getNameAsString() + "'");
         }
         else if(kind == WalkKind::Escapes)
         {
            escapes(args[i],
                    callee ? "passed to '" + callee->getNameAsString() + "'" : "passed through a function pointer");
         }
      }
   }

 public:
   RecordWalkChecker(ASTContext& ctx, DiagnosticsEngine& D, const std::set<const VarDecl*>& assigned)
       : _ctx(ctx), _D(D), _assigned(assigned)
   {
   }

   bool shouldVisitTemplateInstantiations() const
   {
      return true;
   }

   bool VisitArraySubscriptExpr(ArraySubscriptExpr* E)
   {
      QualType record;
      const auto CE = walkOrigin(E->getBase(), record);
      if(CE && !isZero(E->getIdx()))
      {
         warn(E, CE, record, "");
      }
      return true;
   }

   bool VisitBinaryOperator(clang::BinaryOperator* E)
   {
      const auto op = E->getOpcode();
      if(op == BO_Assign)
      {
         // Stored in a global, a member or through a pointer: not followed. A local variable is followed while
         // it keeps its initializer only, but a pointer it is assigned later is not its initializer: not warned.
         if(storesAway(E->getLHS()))
         {
            escapes(E->getRHS(), "stored");
         }
         return true;
      }
      if(op != BO_Add && op != BO_Sub && op != BO_AddAssign && op != BO_SubAssign)
      {
         return true;
      }
      const auto lhs_pointer = E->getLHS()->getType()->isPointerType();
      const auto pointer = lhs_pointer ? E->getLHS() : E->getRHS();
      const auto offset = lhs_pointer ? E->getRHS() : E->getLHS();
      // A difference of two pointers moves nothing: only an integer offset walks.
      if(!pointer->getType()->isPointerType() || !offset->getType()->isIntegralOrUnscopedEnumerationType())
      {
         return true;
      }
      QualType record;
      const auto CE = walkOrigin(pointer, record);
      if(CE && !isZero(offset))
      {
         warn(E, CE, record, "");
      }
      return true;
   }

   bool VisitUnaryOperator(clang::UnaryOperator* E)
   {
      QualType record;
      const auto CE = E->isIncrementDecrementOp() ? walkOrigin(E->getSubExpr(), record) : nullptr;
      if(CE)
      {
         warn(E, CE, record, "");
      }
      return true;
   }

   bool VisitCallExpr(CallExpr* E)
   {
      // In a template, a call that depends on its arguments has no callee yet, as if through a function pointer: its
      // instantiations, which have one, are visited instead.
      if(!E->isInstantiationDependent())
      {
         checkArguments(E, E->getDirectCallee(), E->getArgs(), E->getNumArgs());
      }
      return true;
   }

   bool VisitCXXConstructExpr(CXXConstructExpr* E)
   {
      checkArguments(E, E->getConstructor(), E->getArgs(), E->getNumArgs());
      return true;
   }

   bool VisitVarDecl(VarDecl* VD)
   {
      if(VD->hasGlobalStorage() && VD->getInit())
      {
         escapes(VD->getInit(), "stored");
      }
      return true;
   }

   bool VisitInitListExpr(InitListExpr* E)
   {
      for(const auto init : E->inits())
      {
         if(init)
         {
            escapes(init, "stored");
         }
      }
      return true;
   }

   bool VisitCXXConstructorDecl(CXXConstructorDecl* CD)
   {
      for(const auto init : CD->inits())
      {
         if(init->isMemberInitializer() && init->getInit())
         {
            escapes(init->getInit(), "stored");
         }
      }
      return true;
   }

   bool VisitReturnStmt(ReturnStmt* S)
   {
      if(S->getRetValue())
      {
         escapes(S->getRetValue(), "returned");
      }
      return true;
   }
};

class HLSASTConsumer : public ASTConsumer
{
   CompilerInstance& _CI;
   DiagnosticsEngine& _D;
   SourceManager& _SM;
   MangleContext* _MC;
   PrintingPolicy _PP;
   const std::string _archXML;
   const int _parseAction;
   const std::set<std::string> _topFunctionNames;

   std::list<pragma_line_t> _pragmas;
   std::set<const FunctionDecl*> _validatedTopFunctions;

   /// Pragma lines written in a function template (or in a member function of a class template), owned by the
   /// template: they are analyzed again for every instantiation.
   struct template_pragmas_t
   {
      std::list<pragma_line_t> lines;
      /// Number of leading lines already analyzed on the dependent template pattern
      std::list<pragma_line_t>::size_type analyzedOnPattern = 0;
   };
   /// Pragma lines of each function template, by canonical declaration of the template pattern
   std::map<const FunctionDecl*, template_pragmas_t> _templatePragmas;
   /// Instantiations, by canonical declaration, that the pragma lines of their template were already analyzed for
   std::set<const FunctionDecl*> _analyzedInstantiations;
   /// Diagnostics reported while analyzing pragma lines: see ReportedDiagnostics
   std::set<reported_diag_t> _reportedDiagnostics;

   std::map<std::string, func_attr_t> _func_attributes;

   HLSPragmaHandler::HLSPragmaParserSet _parsers;

   std::map<std::string, std::shared_ptr<HLSPragmaAnalyzer>> _analyzers;

   inline void Report(const SourceLocation& loc, DiagnosticsEngine::Level level, StringRef msg) const
   {
      ::Report(_D, loc, level, msg);
   }
   inline void ReportError(const SourceLocation& loc, StringRef msg) const
   {
      ::Report(_D, loc, DiagnosticsEngine::Error, msg);
   }

   inline std::string MangledName(NamedDecl* FD) const
   {
      return ::MangledName(_MC, FD);
   }

   inline func_attr_t& GetFuncAttr(FunctionDecl* FD)
   {
      return ::GetFuncAttr(_func_attributes, _MC, FD);
   }

   SourceLocation ExpansionBegin(const Decl* D) const
   {
#if PANDA_LLVM_CLANG_MAJOR >= 7
      return _SM.getExpansionLoc(D->getBeginLoc());
#else
      return _SM.getExpansionLoc(D->getLocStart());
#endif
   }

   SourceLocation ExpansionEnd(const Decl* D) const
   {
#if PANDA_LLVM_CLANG_MAJOR >= 7
      return _SM.getExpansionLoc(D->getEndLoc());
#else
      return _SM.getExpansionLoc(D->getLocEnd());
#endif
   }

   /// Searches the declarations of DC parsed so far for the function the pragma at loc (an expansion location) is
   /// written for: the function whose declaration contains loc, or else the function whose declaration begins first
   /// after loc in the file of loc. Only the declarations are compared, never the text in between: attributes, macros,
   /// extern "C" and the lines of an inactive preprocessor branch do not separate a pragma from its function.
   void FindPragmaTarget(const DeclContext* DC, const SourceLocation& loc, const FunctionDecl*& target,
                         SourceLocation& target_begin, bool& inside) const
   {
      for(const auto* D : DC->decls())
      {
         if(inside)
         {
            return;
         }
         if(D->isImplicit())
         {
            continue;
         }
         const Decl* named = D;
         if(const auto FrD = dyn_cast<FriendDecl>(D))
         {
            named = FrD->getFriendDecl();
            if(!named)
            {
               continue;
            }
         }
         const FunctionDecl* function = nullptr;
         const DeclContext* scope = nullptr;
         if(const auto FTD = dyn_cast<FunctionTemplateDecl>(named))
         {
            function = FTD->getTemplatedDecl();
         }
         else if(const auto FD = dyn_cast<FunctionDecl>(named))
         {
            function = FD;
         }
         else if(const auto CTD = dyn_cast<ClassTemplateDecl>(named))
         {
            scope = CTD->getTemplatedDecl();
         }
         else if(isa<NamespaceDecl>(named) || isa<CXXRecordDecl>(named) || isa<LinkageSpecDecl>(named))
         {
            scope = cast<DeclContext>(named);
         }
         if(!function && !scope)
         {
            continue;
         }
         // The range of a function template, or of a member function defined out of its class template, begins at the
         // template parameter list.
         const auto begin = ExpansionBegin(D);
         const auto end = ExpansionEnd(D);
         if(begin.isInvalid() || end.isInvalid() || _SM.isBeforeInTranslationUnit(end, loc) ||
            (target && !_SM.isBeforeInTranslationUnit(begin, target_begin)))
         {
            continue;
         }
         if(!_SM.isBeforeInTranslationUnit(loc, begin))
         {
            // D contains the pragma.
            if(function)
            {
               target = function;
               inside = true;
               return;
            }
            FindPragmaTarget(scope, loc, target, target_begin, inside);
         }
         else if(function)
         {
            if(_SM.getFileID(begin) == _SM.getFileID(loc))
            {
               target = function;
               target_begin = begin;
            }
         }
         else
         {
            FindPragmaTarget(scope, loc, target, target_begin, inside);
         }
      }
   }

   /// The canonical declaration of the function the pragma p is written for: the function whose body was being parsed
   /// when it was read, or else the function whose declaration contains it or follows it, as FindPragmaTarget finds.
   /// The functions do not reach the analyzer in source order (the member functions defined in a class come before the
   /// function templates of the enclosing namespace, the definition of a member function may come before the class
   /// that declares it, an instantiation comes at the end of the translation unit), so the position of a pragma with
   /// respect to the function being analyzed does not tell whose pragma it is. Searched only when the pragma precedes
   /// the end of FD, which is analyzed: all that is written before it is parsed.
   const FunctionDecl* PragmaTarget(pragma_line_t& p, const FunctionDecl* FD)
   {
      if(p.target)
      {
         return p.target;
      }
      const auto loc = _SM.getExpansionLoc(p.loc);
      const auto fd_end = ExpansionEnd(FD);
      if(loc.isInvalid() || fd_end.isInvalid() || !_SM.isBeforeInTranslationUnit(loc, fd_end))
      {
         return nullptr;
      }
      if(p.owner)
      {
         // A pragma read right after the closing brace of a function is not in its body.
         const auto* body = p.owner->getBody();
         if(body &&
#if PANDA_LLVM_CLANG_MAJOR >= 7
            !_SM.isBeforeInTranslationUnit(loc, _SM.getExpansionLoc(body->getBeginLoc())) &&
            _SM.isBeforeInTranslationUnit(loc, _SM.getExpansionLoc(body->getEndLoc()))
#else
            !_SM.isBeforeInTranslationUnit(loc, _SM.getExpansionLoc(body->getLocStart())) &&
            _SM.isBeforeInTranslationUnit(loc, _SM.getExpansionLoc(body->getLocEnd()))
#endif
         )
         {
            p.target = p.owner->getCanonicalDecl();
            return p.target;
         }
      }
      const FunctionDecl* target = nullptr;
      SourceLocation target_begin;
      bool inside = false;
      FindPragmaTarget(FD->getASTContext().getTranslationUnitDecl(), loc, target, target_begin, inside);
      if(target)
      {
         p.target = target->getCanonicalDecl();
      }
      return p.target;
   }

   /// True when the pragma p is written for FD, or for the template FD is an instance of.
   bool isPragmaOf(pragma_line_t& p, const FunctionDecl* FD)
   {
      const auto* target = PragmaTarget(p, FD);
      if(!target)
      {
         return false;
      }
      const auto* pattern = FD->getTemplateInstantiationPattern();
      return target == FD->getCanonicalDecl() || (pattern && target == pattern->getCanonicalDecl());
   }

   bool isSelectedTopFunction(const FunctionDecl* FD) const
   {
      return _topFunctionNames.find(FD->getNameAsString()) != _topFunctionNames.end() ||
             _topFunctionNames.find(FD->getQualifiedNameAsString()) != _topFunctionNames.end();
   }

   bool isAcOrApRecordType(const QualType& type) const
   {
      const auto* recordType = type->getAs<RecordType>();
      if(!recordType)
      {
         return false;
      }

      const auto* recordDecl = recordType->getDecl();
      const auto sourceFile = _SM.getPresumedLoc(recordDecl->getLocation(), false).getFilename();
      const auto filename = std::string(sourceFile ? sourceFile : "");
      if(filename.find("/ac_types/") != std::string::npos || filename.find("/ap_types/") != std::string::npos ||
         filename.find("ac_int.h") != std::string::npos || filename.find("ac_fixed.h") != std::string::npos ||
         filename.find("ac_float.h") != std::string::npos || filename.find("ac_complex.h") != std::string::npos ||
         filename.find("ac_channel.h") != std::string::npos || filename.find("ac_matrix.h") != std::string::npos ||
         filename.find("ap_int.h") != std::string::npos || filename.find("ap_fixed.h") != std::string::npos)
      {
         return true;
      }

      const auto* specializationDecl = dyn_cast<ClassTemplateSpecializationDecl>(recordDecl);
      if(!specializationDecl || !specializationDecl->getSpecializedTemplate())
      {
         return false;
      }
      const auto templateName = specializationDecl->getSpecializedTemplate()->getQualifiedNameAsString();
      return templateName.compare(0, 3, "ac_") == 0 || templateName.compare(0, 3, "ap_") == 0;
   }

   bool isUnsupportedTopAggregateType(const QualType& type) const
   {
      return type->isRecordType() && !isAcOrApRecordType(type);
   }

   bool validateTopFunctionSignature(FunctionDecl* FD)
   {
      if(!(_parseAction & ParseAction_Analyze) || !FD->hasBody() || !isSelectedTopFunction(FD) ||
         !_validatedTopFunctions.insert(FD->getCanonicalDecl()).second)
      {
         return true;
      }

      bool valid = true;
      if(isUnsupportedTopAggregateType(FD->getReturnType()))
      {
         ReportError(FD->getLocation(), "Top function returns an aggregate type by value; use a void top function with "
                                        "an output pointer or reference instead");
         valid = false;
      }
      for(const auto* parameter : FD->parameters())
      {
         if(isUnsupportedTopAggregateType(parameter->getType()))
         {
            ReportError(parameter->getLocation(), "Top function parameter is an aggregate type passed by value; use "
                                                  "a pointer or reference instead");
            valid = false;
         }
      }
      return valid;
   }

   void AnalyzePragma(FunctionDecl* FD, const pragma_line_t& p) const
   {
      auto analyzer_it = _analyzers.find(p.id);
      if(analyzer_it != _analyzers.end())
      {
         analyzer_it->second->operator()(FD, p);
      }
      else
      {
         Report(p.loc, DiagnosticsEngine::Level::Warning, "Unknown HLS pragma class");
      }
   }

   /// Moves to taken the pending pragma lines written for FD (see PragmaTarget). A pragma that needs a definition stays
   /// pending when this declaration of FD has no body: a later definition of the same function takes it, wherever it
   /// is, such as in the file that includes the header with the declaration.
   void TakePragmas(const FunctionDecl* FD, std::list<pragma_line_t>& taken)
   {
      for(auto it = _pragmas.begin(); it != _pragmas.end();)
      {
         if(isPragmaOf(*it, FD) && !waitsForDefinition(*it, FD))
         {
            taken.splice(taken.end(), _pragmas, it++);
         }
         else
         {
            ++it;
         }
      }
   }

   void DebugPragma(const pragma_line_t& pragma_line) const
   {
      LLVM_DEBUG({
         dbgs() << "  " << pragma_line.loc.printToString(_SM) << " " << pragma_line.id;
         for(auto& attr : pragma_line.attrs)
         {
            dbgs() << " " << attr.first.id << (attr.second.size() ? ("=" + attr.second) : "");
         }
         dbgs() << "\n";
      });
   }

   /// The pattern whose pragma lines FD takes: FD itself for a dependent template pattern, the pattern FD was
   /// instantiated from for an instantiation, nullptr otherwise.
   static const FunctionDecl* GetTemplatePattern(FunctionDecl* FD)
   {
      if(FD->isDependentContext())
      {
         return FD;
      }
      if(FD->isTemplateInstantiation())
      {
         return FD->getTemplateInstantiationPattern();
      }
      return nullptr;
   }

   void AnalyzeFunctionDecl(FunctionDecl* FD)
   {
      auto fd_end = FD->getSourceRange().getEnd();
      if(FD->hasBody())
      {
         fd_end =
#if PANDA_LLVM_CLANG_MAJOR >= 7
             FD->getBody()->getEndLoc();
#else
             FD->getBody()->getLocEnd();
#endif
      }
      // An instantiation is analyzed with the pragma lines of its template, so the diagnostics they raise are reported
      // once, not once per instantiation.
      struct DiagnosticsFilter
      {
         std::set<reported_diag_t>* previous;
         explicit DiagnosticsFilter(std::set<reported_diag_t>* reported) : previous(ReportedDiagnostics)
         {
            ReportedDiagnostics = reported;
         }
         ~DiagnosticsFilter()
         {
            ReportedDiagnostics = previous;
         }
      } diagnosticsFilter(&_reportedDiagnostics);
      // The loop form of #pragma HLS pipeline is injected only when optimizing. Its II expressions are evaluated in
      // every function that is code-generated, including the ones in system headers.
      if((_parseAction & ParseAction_Optimize) && !FD->isDependentContext())
      {
         ResolvePipelineIIExpressions(_CI, FD);
      }
      if(_SM.isInSystemHeader(fd_end) || FD->isImplicit() || FD->isInStdNamespace())
      {
         return;
      }
      if((_parseAction & ParseAction_Optimize) && FD->hasBody())
      {
         UnrollLoopsNestedInPipelinedLoops(FD->getASTContext(), FD->getBody(), FD);
      }
      // An instantiation may reach the consumer before its pattern: a function template in a namespace is handed over
      // when the namespace is closed, while a deduced return type or a constant evaluation instantiates it at once.
      // The pattern takes its pragmas first.
      if(!FD->isDependentContext() && FD->isTemplateInstantiation())
      {
         const auto pattern = FD->getTemplateInstantiationPattern();
         if(pattern && pattern->isDependentContext())
         {
            AnalyzeFunctionDecl(pattern);
         }
      }
      // The pragma lines written in a function template belong to the template: they are kept and analyzed for every
      // instantiation.
      const auto pattern = GetTemplatePattern(FD);
      const auto template_pragmas = pattern ? &_templatePragmas[pattern->getCanonicalDecl()] : nullptr;
      if(template_pragmas)
      {
         TakePragmas(FD, template_pragmas->lines);
      }
      if(FD->isDependentContext())
      {
         // Only some analyzers handle a pragma on the template pattern itself.
         auto it = template_pragmas->lines.begin();
         std::advance(it, template_pragmas->analyzedOnPattern);
         for(; it != template_pragmas->lines.end(); ++it)
         {
            const auto analyzer_it = _analyzers.find(it->id);
            if(analyzer_it != _analyzers.end() && analyzer_it->second->allowDependentFunctionDecl())
            {
               AnalyzePragma(FD, *it);
            }
         }
         template_pragmas->analyzedOnPattern = template_pragmas->lines.size();
         return;
      }
      if(!validateTopFunctionSignature(FD))
      {
         return;
      }
      LLVM_DEBUG({
         dbgs() << "Parse " << std::string(FD->Decl::getDeclKindName()) << ": " << FD->getDeclName().getAsString()
                << " - " << MangledName(FD) << "\n";
      });
      if(template_pragmas)
      {
         // An instantiation is analyzed once, when its definition is available.
         if(FD->hasBody() && _analyzedInstantiations.insert(FD->getCanonicalDecl()).second)
         {
            LLVM_DEBUG(dbgs() << "Analyze pragmas of template pattern " << pattern->getQualifiedNameAsString() << "\n");
            for(const auto& pragma_line : template_pragmas->lines)
            {
               DebugPragma(pragma_line);
               AnalyzePragma(FD, pragma_line);
            }
         }
      }
      else
      {
         std::list<pragma_line_t> pragma_lines;
         TakePragmas(FD, pragma_lines);
         for(const auto& pragma_line : pragma_lines)
         {
            DebugPragma(pragma_line);
            AnalyzePragma(FD, pragma_line);
         }
      }
      if(FD->hasBody())
      {
         LLVM_DEBUG(dbgs() << "Finalize " << MangledName(FD) << "\n");
         for(auto& pa : _analyzers)
         {
            pa.second->finalize(FD);
         }
      }
   }

   /// The II expressions of the lambdas in the initializer of VD must be evaluated before the code generation, as the
   /// ones in AnalyzeFunctionDecl
   void AnalyzeVarDecl(const VarDecl* VD) const
   {
      if(_parseAction & ParseAction_Optimize)
      {
         ResolvePipelineIIExpressions(_CI, VD);
      }
   }

   void UpdateXML(const std::string& filename)
   {
      pugi::xml_document doc;
      if(std::ifstream(filename.c_str()).good())
      {
         pugi::xml_document e;
         pugi::xml_node n;
         auto result = e.load_file(filename.c_str());
         if(!result)
         {
            ReportError(SourceLocation(), "Error parsing architecutre XML file: " + std::string(result.description()));
            return;
         }
         if((n = e.child("module")))
         {
            for(auto& f : n)
            {
               func_attr_t func;
               std::string funcSymbol = f.attribute("symbol").value();
               if(funcSymbol.empty())
               {
                  ReportError(SourceLocation(), "Invalid architecture XML file: '" + filename + "'");
                  continue;
               }
               f >> func;
               _func_attributes[funcSymbol] = func;
            }
         }
      }

      auto funcs = doc.append_child("module");
      for(auto& id_func : _func_attributes)
      {
         auto func = funcs.append_child("function");
         func << id_func.second;
      }

      doc.save_file(filename.c_str(), "  ", pugi::format_indent | pugi::format_no_empty_element_tags);
   }

 public:
   HLSASTConsumer(CompilerInstance& CI, PrintingPolicy& pp, const std::string outdir, int _pa,
                  const std::set<std::string>& topFunctionNames)
       : _CI(CI),
         _D(CI.getASTContext().getDiagnostics()),
         _SM(CI.getASTContext().getSourceManager()),
         _MC(CI.getASTContext().createMangleContext()),
         _PP(pp),
         _archXML(outdir + "/architecture.xml"),
         _parseAction(_pa),
         _topFunctionNames(topFunctionNames)
   {
      auto& ctx = CI.getASTContext();
#define ADD_HANDLER(Name, ...)                                                                 \
   do                                                                                          \
   {                                                                                           \
      const auto _handler = std::make_shared<Name>(__VA_ARGS__);                               \
      _parsers[Name::PragmaKeyword] = std::static_pointer_cast<HLSPragmaParser>(_handler);     \
      _analyzers[Name::PragmaKeyword] = std::static_pointer_cast<HLSPragmaAnalyzer>(_handler); \
   } while(false)

      ADD_HANDLER(InterfaceHLSPragmaHandler, CI, _PP, _pa, _func_attributes);
      ADD_HANDLER(DataflowHLSPragmaHandler, ctx, _PP, _pa, _func_attributes);
      // Function pipelining needs ParseAction_Analyze, loop pipelining ParseAction_Optimize: the handler checks them
      ADD_HANDLER(PipelineHLSPragmaHandler, CI, _PP, _pa, _func_attributes);

      if(_pa & ParseAction_Analyze)
      {
         ADD_HANDLER(CacheHLSPragmaHandler, ctx, _PP, _func_attributes);
         ADD_HANDLER(BusHLSPragmaHandler, ctx, _PP, _func_attributes);
      }

      if(_pa & ParseAction_Optimize)
      {
         ADD_HANDLER(InlineHLSPragmaHandler, ctx, _PP, _func_attributes);
         ADD_HANDLER(UnrollHLSPragmaHandler, ctx, _PP, _func_attributes);
         ADD_HANDLER(ArrayPartitionHLSPragmaHandler, ctx, _PP, _func_attributes);
      }

#undef ADD_HANDLER

      LLVM_DEBUG(dbgs() << "Supported pragmas:\n");
#ifndef NDEBUG
      for(auto& it : _analyzers)
      {
         LLVM_DEBUG(dbgs() << " - " << it.first << "\n");
      }
#endif
   }

   ~HLSASTConsumer()
   {
      delete _MC;
   }

   void addPragmaHandler(Preprocessor& PP)
   {
      PP.AddPragmaHandler(new HLSPragmaHandler("HLS", _parsers, _pragmas, _CI));
      PP.AddPragmaHandler(new HLSPragmaHandler("hls", _parsers, _pragmas, _CI));
      PP.AddPragmaHandler(new HLSPragmaHandler("bambu", _parsers, _pragmas, _CI));
#if PANDA_LLVM_CLANG_MAJOR >= 9
      // #pragma HLS pipeline needs the token just before the pragma to tell a loop pragma from a function one
      const auto pipeline_it = _parsers.find(PipelineHLSPragmaHandler::PragmaKeyword);
      if(pipeline_it != _parsers.end())
      {
         const auto pipelineHandler = std::static_pointer_cast<PipelineHLSPragmaHandler>(pipeline_it->second);
         PP.setTokenWatcher([pipelineHandler](const Token& T) { pipelineHandler->TokenSeen(T); });
      }
#endif
   }

   /// True when the pragma needs a function body and FD is only a declaration: the pragma is left for the definition of
   /// the same function, or reported as not associated to any declaration when no definition follows.
   bool waitsForDefinition(const pragma_line_t& p, const FunctionDecl* FD) const
   {
      const auto analyzer_it = _analyzers.find(p.id);
      return analyzer_it != _analyzers.end() && analyzer_it->second->requiresDefinition() &&
             !FD->doesThisDeclarationHaveABody();
   }

   bool HandleTopLevelDecl(DeclGroupRef DG) override
   {
      std::deque<Decl*> declQueue(DG.begin(), DG.end());
      while(declQueue.size())
      {
         auto decl = declQueue.front();
         declQueue.pop_front();
         if(auto FD = dyn_cast<FunctionDecl>(decl))
         {
            AnalyzeFunctionDecl(FD);
         }
         else if(auto VD = dyn_cast<VarDecl>(decl))
         {
            AnalyzeVarDecl(VD);
         }
         else if(auto FTD = dyn_cast<FunctionTemplateDecl>(decl))
         {
            AnalyzeFunctionDecl(FTD->getTemplatedDecl());
         }
         else if(auto CTD = dyn_cast<ClassTemplateDecl>(decl))
         {
            declQueue.push_back(CTD->getTemplatedDecl());
         }
         else if(auto CMD = dyn_cast<CXXMethodDecl>(decl))
         {
            AnalyzeFunctionDecl(CMD);
         }

         else if(isa<DeclContext>(decl))
         {
            auto declContext = cast<DeclContext>(decl);
            if(declContext->isStdNamespace())
               continue;
            declQueue.insert(declQueue.end(), declContext->decls_begin(), declContext->decls_end());
         }
      }
      return true;
   }

   /// Instantiation of a static data member or of a variable template
   void HandleCXXStaticMemberVarInstantiation(VarDecl* VD) override
   {
      AnalyzeVarDecl(VD);
   }

   void HandleInlineFunctionDefinition(FunctionDecl* FD) override
   {
      AnalyzeFunctionDecl(FD);
   }

   // void HandleTagDeclDefinition(TagDecl* FD) override
   // {
   //    for(auto d : FD->decls())
   //    {
   //       if(auto fd = dyn_cast<FunctionDecl>(d))
   //       {
   //          AnalyzeFunctionDecl(fd);
   //       }
   //    }
   // }

   // void HandleCXXImplicitFunctionInstantiation(FunctionDecl* FD) override
   // {
   //    AnalyzeFunctionDecl(FD);
   // }

   void HandleTranslationUnit(ASTContext& ctx) override
   {
      AssignedVarCollector assigned;
      assigned.TraverseDecl(ctx.getTranslationUnitDecl());
      RecordWalkChecker(ctx, _D, assigned.assigned).TraverseDecl(ctx.getTranslationUnitDecl());

      while(_pragmas.size())
      {
         const pragma_line_t p = _pragmas.front();
         _pragmas.pop_front();
         Report(p.loc, DiagnosticsEngine::Warning, "HLS pragma not associated to any decl");
      }

      if(_parseAction & ParseAction_Analyze)
      {
#if PANDA_LLVM_CLANG_MAJOR >= 13
         // Read by the CSROA plugin, which exists from LLVM 13.
         AddImplicitCopies(ctx);
#endif
         UpdateXML(_archXML);
      }
#if PANDA_LLVM_CLANG_MAJOR < 13
      (void)ctx;
#endif
   }

   /// Adds to the function entries of architecture.xml the copy and move members generated by the compiler.
   void AddImplicitCopies(ASTContext& ctx)
   {
      std::map<std::string, std::string> members;
      ImplicitCopyCollector(_MC, members).TraverseDecl(ctx.getTranslationUnitDecl());
      for(const auto& [symbol, name] : members)
      {
         auto& attrs = _func_attributes[symbol].attrs;
         attrs.emplace(key_loc_t("symbol", SourceLocation()), symbol);
         attrs.emplace(key_loc_t("name", SourceLocation()), name);
         attrs[key_loc_t("implicit_copy", SourceLocation())] = "1";
      }
   }
};

class EmptyASTConsumer : public ASTConsumer
{
 public:
   EmptyASTConsumer() = default;
};

namespace clang
{
   class ASTAnalyzer : public PluginASTAction
   {
      int _action;
      std::string _outdir;
      bool _cppflag;
      std::set<std::string> _topFunctionNames;

    protected:
      std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance& CI, StringRef InFile) override
      {
         if(_action)
         {
            auto pp = PrintingPolicy(LangOptions());
            if(_cppflag)
            {
               pp.adjustForCPlusPlus();
            }
            auto pragmaConsumer = make_unique<HLSASTConsumer>(CI, pp, _outdir, _action, _topFunctionNames);
            pragmaConsumer->addPragmaHandler(CI.getPreprocessor());
            return pragmaConsumer;
         }
         return make_unique<EmptyASTConsumer>();
      }

      bool ParseArgs(const CompilerInstance& CI, const std::vector<std::string>& args) override
      {
         DiagnosticsEngine& D = CI.getDiagnostics();
         for(size_t i = 0, e = args.size(); i != e;)
         {
            auto& arg = args.at(i++);
            if(arg == "-action")
            {
               if(i >= e)
               {
                  D.Report(D.getCustomDiagID(DiagnosticsEngine::Error, "missing outputdir argument"));
                  return false;
               }
               const auto& action = args.at(i++);
               if(action == "analyze")
               {
                  _action |= ParseAction_Analyze;
               }
               else if(action == "optimize")
               {
                  _action |= ParseAction_Optimize;
               }
            }
            else if(arg == "-outputdir")
            {
               if(i >= e)
               {
                  D.Report(D.getCustomDiagID(DiagnosticsEngine::Error, "missing outputdir argument"));
                  return false;
               }
               _outdir = args.at(i++);
            }
            else if(arg == "-cppflag")
            {
               _cppflag = true;
            }
            else if(arg == "-top-fname")
            {
               if(i >= e)
               {
                  D.Report(D.getCustomDiagID(DiagnosticsEngine::Error, "missing top function name argument"));
                  return false;
               }
               const auto& topFunctionNames = args.at(i++);
               size_t begin = 0;
               while(begin <= topFunctionNames.size())
               {
                  const auto end = topFunctionNames.find(',', begin);
                  const auto topFunctionName = topFunctionNames.substr(begin, end - begin);
                  if(!topFunctionName.empty())
                  {
                     _topFunctionNames.insert(topFunctionName);
                  }
                  if(end == std::string::npos)
                  {
                     break;
                  }
                  begin = end + 1;
               }
            }
            else if(arg == "-transform-remarks")
            {
               TransformRemarks = true;
            }
            else if(arg == "-help")
            {
               PrintHelp(errs());
               return true;
            }
         }

         if(_outdir.empty() && (_action & ParseAction_Analyze))
         {
            D.Report(D.getCustomDiagID(DiagnosticsEngine::Error, "Output directory not specified"));
         }
         return true;
      }

      void PrintHelp(raw_ostream& ros)
      {
         ros << "Help for ASTAnalyzer plugin:\n"
             << " -outputdir <directory>\n"
             << "   Directory where the architecture.xml file will be written\n"
             << " -cppflag\n"
             << "   Input source file is C++\n"
             << " -top-fname <function[,function...]>\n"
             << "   Check the selected top function signatures\n"
             << " -transform-remarks\n"
             << "   Remark the HLS pragma requests that are accepted but cannot be honored as written\n";
      }

      PluginASTAction::ActionType getActionType() override
      {
         return AddBeforeMainAction;
      }

    public:
      ASTAnalyzer() : _action(ParseAction_None), _outdir(""), _cppflag(false)
      {
      }
      ASTAnalyzer(const ASTAnalyzer& step) = delete;
      ASTAnalyzer& operator=(const ASTAnalyzer&) = delete;
   };

#ifdef _WIN32

   void initializeplugin_ASTAnalyzer()
   {
      static FrontendPluginRegistry::Add<ASTAnalyzer> X("ASTAnalyzer",
                                                        "Analyze Clang AST to retrieve information useful for PandA");
   }
#endif
} // namespace clang

#ifndef _WIN32
static FrontendPluginRegistry::Add<ASTAnalyzer> X("ASTAnalyzer",
                                                  "Analyze Clang AST to retrieve information useful for PandA");
#endif
