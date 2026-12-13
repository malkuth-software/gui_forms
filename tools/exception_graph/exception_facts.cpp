// exception_facts: the exception facts of one translation unit, for gate
// G-EXC-1 (tools/check_exception_edges.py graph). Derived from the code
// audit's gfsym extractor (ecosystem audit, 2026-11-26): the same libtooling
// frame (one unit, its real compile command, roots deciding first-party),
// writing what exception propagation needs instead of the symbol graph.
//
// One record per line, tab-separated:
//
//   N id noexcept file line name   a function this unit defines; noexcept
//                                  is 1 (cannot throw), 0, or d (a
//                                  destructor whose specification is not
//                                  evaluated yet: noexcept unless written
//                                  noexcept(false))
//   K id try parent types          a try block in function id: its region,
//                                  the enclosing region (0: none) and the
//                                  types its handlers catch, joined by |
//                                  ("..." for catch (...))
//   T id try type                  a throw of type in region try; a bare
//                                  `throw;` throws the types of the handler
//                                  it is in ("..." when unknown), and in a
//                                  catch (...) handler it is ^R: whatever
//                                  reached the handlers of try region R
//                                  (the gate computes it); an
//                                  allocating operator new throws
//                                  std::bad_alloc
//   C id try callee                a call in region try (a direct call, a
//                                  constructor, a virtual call to the
//                                  method it names)
//   A id try target                a function's name taken in region try
//                                  (its address, a member pointer): the
//                                  gate follows it as a call from here
//   G id try target callee         a function's name passed as an argument
//                                  of a direct call to callee in region try
//                                  (a slot body handed to the C ABI's
//                                  call_slot, an operation to translate):
//                                  the gate follows it as a call from here
//                                  (as A), unless callee is a declared
//                                  boundary (tools/exception_edges.toml,
//                                  [[boundary]]), which calls it behind a
//                                  handler that catches everything
//   H id try target callee         a callable object (a class with a call
//                                  operator) passed as an argument of a
//                                  direct call to callee in region try:
//                                  target is each of its call operators.
//                                  The call itself is followed through the
//                                  callee's body (C records); when callee is
//                                  a declared boundary, the gate also reads
//                                  the target's indirect calls (I) as made
//                                  behind that boundary's handler
//   I id try kind                  an indirect call the gate cannot follow:
//                                  kind std_function (std::function's call
//                                  operator) or unique_callback (the call
//                                  operator of STXlib's UniqueCallback,
//                                  stxlib::detail::UniqueCallbackOf in
//                                  stxlib/unique_callback.hpp), which the
//                                  gate treats as an edge of its own
//   P target signature             a function whose name is taken in a
//                                  constant initializer (a static or
//                                  constexpr table): not a call from the
//                                  function that holds the table; the
//                                  gate links it to every call through a
//                                  pointer of the same signature (X)
//   X id try signature             a call through a function pointer or a
//                                  member function pointer of that
//                                  signature in region try
//   O base override                a method and an override of it
//   B type base                    a class and one of its direct bases
//
// Function ids are USRs; a function with internal linkage gets its file
// appended, so two helpers of one name in two files stay apart. Types are
// printed fully qualified, without class keywords or inline namespaces.
// The extractor never judges: tools/check_exception_edges.py propagates.
//
// The unit's own compile command is adjusted before parsing (adjust_command):
// the Clang headers come from the LLVM the tool was built against
// (-resource-dir, set at build time by build.sh: libtooling would otherwise
// look beside this binary and find none, which failed every unit); compiler
// plugins (-fplugin, -fpass-plugin, -Xclang -load) are dropped, since they
// are built for the compiler, not for this process, and only diagnose;
// warnings are off and never errors, so a project's -Werror cannot fail the
// parse of a unit the compiler itself accepts. A C or Objective-C unit (no
// exceptions exist there) is written as an empty facts file, and run.sh
// lists such units apart as "C unit, no edges".

#include "clang/AST/ASTConsumer.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/StmtCXX.h"
#include "clang/Basic/Builtins.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Frontend/FrontendAction.h"
#include "clang/UnifiedSymbolResolution/USRGeneration.h"
#include "clang/Tooling/ArgumentsAdjusters.h"
#include "clang/Tooling/CommonOptionsParser.h"
#include "clang/Tooling/Tooling.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"

#include <cstddef>
#include <string>
#include <vector>

using namespace clang;

static llvm::cl::OptionCategory Category("exception_facts");
static llvm::cl::opt<std::string> OutPath("out", llvm::cl::desc("facts file"), llvm::cl::Required,
                                          llvm::cl::cat(Category));
static llvm::cl::opt<std::string> RootPath("root", llvm::cl::desc("first-party root directory"),
                                           llvm::cl::cat(Category));

namespace {

std::string gRoot;

std::string clean(llvm::StringRef Text) {
    std::string Out;
    Out.reserve(Text.size());
    for (char C : Text) {
        Out.push_back((C == '\t' || C == '\n' || C == '\r') ? ' ' : C);
    }
    return Out;
}

class Facts {
public:
    Facts(ASTContext &Context, llvm::raw_ostream &Out) : Context(Context), SM(Context.getSourceManager()), Out(Out) {
        Policy = std::make_unique<PrintingPolicy>(Context.getLangOpts());
        (*Policy).SuppressTagKeyword = true;
        (*Policy).FullyQualifiedName = true;
    }

    llvm::raw_ostream &out() { return Out; }

    std::string fileOf(SourceLocation Location) {
        Location = SM.getExpansionLoc(Location);
        const FileID File = SM.getFileID(Location);
        const llvm::DenseMap<unsigned, std::string>::iterator Found = Files.find(File.getHashValue());
        if (Found != Files.end()) {
            return (*Found).second;
        }
        std::string Name;
        if (const OptionalFileEntryRef Entry = SM.getFileEntryRefForID(File)) {
            Name = std::string((*Entry).getFileEntry().tryGetRealPathName());
            if (Name.empty()) {
                Name = std::string((*Entry).getName());
            }
            if (!gRoot.empty() && llvm::StringRef(Name).starts_with(gRoot)) {
                Name = Name.substr(gRoot.size());
            }
        }
        Files[File.getHashValue()] = Name;
        return Name;
    }

    // The function's id: its USR, with the file for internal linkage; empty
    // when it has none.
    std::string idOf(const FunctionDecl *Function) {
        if (Function == nullptr) {
            return {};
        }
        const Decl *Key = (*Function).getCanonicalDecl();
        const llvm::DenseMap<const Decl *, std::string>::iterator Found = Ids.find(Key);
        if (Found != Ids.end()) {
            return (*Found).second;
        }
        llvm::SmallString<256> Usr;
        std::string Id;
        if (!index::generateUSRForDecl(Function, Usr) && !Usr.empty()) {
            Id = clean(Usr);
            if (!(*Function).isExternallyVisible() || (*Function).isMain()) {
                Id += "@@" + fileOf((*Function).getLocation());
            }
        }
        Ids[Key] = Id;
        return Id;
    }

    // A declaration in the interface and its implementation share a
    // Clang USR. Never join methods by selector spelling alone.
    std::string methodId(const ObjCMethodDecl *Method) {
        llvm::SmallString<256> Usr;
        if (Method == nullptr || index::generateUSRForDecl(Method, Usr)) {
            return {};
        }
        return clean(Usr);
    }

    // A type's name; "..." (any type: the gate assumes it may be anything,
    // and only catch (...) holds it) when there is no type to name: a null
    // QualType (catch (...)'s caught type, an unresolved expression) or a
    // dependent one.
    std::string typeName(QualType Type) {
        if (Type.isNull() || (*Type).isDependentType()) {
            return "...";
        }
        Type = Type.getNonReferenceType().getCanonicalType().getUnqualifiedType();
        if (Type.isNull()) {
            return "...";
        }
        return clean(Type.getAsString(*Policy));
    }

    // A function type's signature for matching pointer calls with table
    // entries: the canonical return and parameter types and the method
    // qualifiers, without the exception specification (a noexcept function
    // converts to a pointer without it). Empty when there is none to read.
    std::string signatureOf(QualType Type, const bool MethodQualifiers = true) {
        if (Type.isNull() || (*Type).isDependentType()) {
            return {};
        }
        const FunctionProtoType *Prototype = (*Type.getCanonicalType()).getAs<FunctionProtoType>();
        if (Prototype == nullptr) {
            return {};
        }
        std::string Text = clean((*Prototype).getReturnType().getCanonicalType().getAsString(*Policy)) + " (";
        for (unsigned Index = 0; Index < (*Prototype).getNumParams(); ++Index) {
            if (Index != 0) {
                Text += ", ";
            }
            Text += clean((*Prototype).getParamType(Index).getCanonicalType().getAsString(*Policy));
        }
        if ((*Prototype).isVariadic()) {
            Text += (*Prototype).getNumParams() == 0 ? "..." : ", ...";
        }
        Text += ")";
        if (MethodQualifiers && (*Prototype).getMethodQuals().hasConst()) {
            Text += " const";
        }
        if (MethodQualifiers && (*Prototype).getRefQualifier() == RQ_LValue) {
            Text += " &";
        }
        if (MethodQualifiers && (*Prototype).getRefQualifier() == RQ_RValue) {
            Text += " &&";
        }
        return Text;
    }

    // A function named in a constant initializer (P), once per unit. A
    // lambda's call operator stands in a table as a plain function pointer
    // (its conversion), so its signature drops the operator's const.
    void tableEntry(const FunctionDecl *Function, const bool MethodQualifiers = true) {
        if (Function == nullptr || !TableEntries.insert((*Function).getCanonicalDecl()).second) {
            return;
        }
        const std::string To = idOf(Function);
        const std::string Signature = signatureOf((*Function).getType(), MethodQualifiers);
        if (!To.empty() && !Signature.empty()) {
            Out << "P\t" << To << '\t' << Signature << '\n';
        }
    }

    // Writes the bases of the class `Type` names, once per unit. Nothing for
    // a null type (catch (...): every unit with one crashed here on a null
    // QualType, 197 of 827 in round 4), a dependent one or a non-class.
    void bases(QualType Type) {
        if (Type.isNull() || (*Type).isDependentType()) {
            return;
        }
        Type = Type.getNonReferenceType().getCanonicalType().getUnqualifiedType();
        if (Type.isNull()) {
            return;
        }
        const CXXRecordDecl *Record = (*Type).getAsCXXRecordDecl();
        if (Record == nullptr || !(*Record).hasDefinition()) {
            return;
        }
        Record = (*Record).getDefinition();
        if (!BasesWritten.insert(Record).second) {
            return;
        }
        for (const CXXBaseSpecifier &Base : (*Record).bases()) {
            if (Base.getType().isNull()) {
                continue;
            }
            Out << "B\t" << typeName(Type) << '\t' << typeName(Base.getType()) << '\n';
            bases(Base.getType());
        }
    }

    ASTContext &Context;
    SourceManager &SM;

private:
    llvm::raw_ostream &Out;
    std::unique_ptr<PrintingPolicy> Policy;
    llvm::DenseMap<unsigned, std::string> Files;
    llvm::DenseMap<const Decl *, std::string> Ids;
    llvm::DenseSet<const CXXRecordDecl *> BasesWritten;
    llvm::DenseSet<const Decl *> TableEntries;
};

// Whether `Var`'s initializer is a constant one: a constexpr variable or one
// of static storage duration (a namespace-scope, class-static or local
// static table). A function named there is a table entry, not a call.
bool constantInitializer(const VarDecl *Var) {
    if (Var == nullptr || (*Var).getInit() == nullptr) {
        return false;
    }
    const bool Result = (*Var).isConstexpr() || (*Var).hasGlobalStorage();
    return Result;
}

// The signature of the function a call through a pointer reaches: the
// pointee of a function pointer or reference, or of the member function
// pointer on the right of .* or ->*. A null type when the callee is neither.
QualType pointerCallType(const Expr *Callee) {
    if (Callee == nullptr) {
        return QualType();
    }
    const Expr *Bare = (*Callee).IgnoreParens();
    if (const BinaryOperator *Member = dyn_cast<BinaryOperator>(Bare)) {
        if ((*Member).isPtrMemOp()) {
            const MemberPointerType *Pointer = (*(*(*Member).getRHS()).getType()).getAs<MemberPointerType>();
            return Pointer == nullptr ? QualType() : (*Pointer).getPointeeType();
        }
    }
    const QualType Type = (*Callee).getType();
    if (Type.isNull()) {
        return QualType();
    }
    if (const PointerType *Pointer = (*Type).getAs<PointerType>()) {
        return (*Pointer).getPointeeType();
    }
    if ((*Type).isFunctionType()) {
        return Type;
    }
    return QualType();
}

bool isStdFunctionCall(const FunctionDecl *Callee) {
    const CXXMethodDecl *Method = dyn_cast_or_null<CXXMethodDecl>(Callee);
    if (Method == nullptr || (*Method).getOverloadedOperator() != OO_Call) {
        return false;
    }
    const CXXRecordDecl *Record = (*Method).getParent();
    if (Record == nullptr || (*Record).getName() != "function") {
        return false;
    }
    return (*Record).isInStdNamespace();
}

// The call operator of STXlib's owning callable: UniqueCallback<Signature>
// names stxlib::detail::UniqueCallbackOf<...> (stxlib/unique_callback.hpp).
// Its body calls the target through a function pointer that make() took,
// so following it as a direct call would find the throw nowhere: it is an
// indirect call of its own, as std::function's is.
bool isUniqueCallbackCall(const FunctionDecl *Callee) {
    const CXXMethodDecl *Method = dyn_cast_or_null<CXXMethodDecl>(Callee);
    if (Method == nullptr || (*Method).getOverloadedOperator() != OO_Call) {
        return false;
    }
    const CXXRecordDecl *Record = (*Method).getParent();
    if (Record == nullptr || (*Record).getName() != "UniqueCallbackOf") {
        return false;
    }
    const NamespaceDecl *Detail = dyn_cast<NamespaceDecl>((*Record).getDeclContext());
    if (Detail == nullptr || (*Detail).getName() != "detail") {
        return false;
    }
    const NamespaceDecl *Library = dyn_cast<NamespaceDecl>((*Detail).getDeclContext());
    if (Library == nullptr || (*Library).getName() != "stxlib") {
        return false;
    }
    return (*(*Library).getDeclContext()).isTranslationUnit();
}

// One function body: regions, throws, calls and names taken.
class BodyWalker : public RecursiveASTVisitor<BodyWalker> {
    using Base = RecursiveASTVisitor<BodyWalker>;

public:
    BodyWalker(Facts &Out, std::string Id) : F(Out), Id(std::move(Id)) {}

    bool shouldVisitImplicitCode() const { return true; }
    bool shouldVisitTemplateInstantiations() const { return false; }

    // A lambda's body is its call operator's, which the unit visitor
    // writes as a function of its own; the lambda's captures run here.
    bool TraverseLambdaExpr(LambdaExpr *Lambda) {
        for (Expr *Init : (*Lambda).capture_inits()) {
            if (Init != nullptr) {
                TraverseStmt(Init);
            }
        }
        return true;
    }

    // A static or constexpr table inside a body: the functions it names are
    // table entries (UnitVisitor writes them as P), not calls from here.
    bool TraverseVarDecl(VarDecl *Var) {
        if (!constantInitializer(Var)) {
            return Base::TraverseVarDecl(Var);
        }
        ConstantDepth = ConstantDepth + 1;
        const bool Result = Base::TraverseVarDecl(Var);
        ConstantDepth = ConstantDepth - 1;
        return Result;
    }

    // A function named in a template argument (Delegate::bind<Object,
    // &Object::method>, a variable of type MemberCall<Object, Method>) is
    // not called or taken here: the instantiation that receives it calls
    // it, or takes it at run time, in its own body, which the unit visitor
    // writes with that body's regions. Counting it here put the call
    // outside the gate the instantiation calls it behind.
    bool TraverseTemplateArgumentLoc(const TemplateArgumentLoc &Argument) {
        TemplateArgumentDepth = TemplateArgumentDepth + 1;
        const bool Result = Base::TraverseTemplateArgumentLoc(Argument);
        TemplateArgumentDepth = TemplateArgumentDepth - 1;
        return Result;
    }

    bool TraverseTemplateArgument(const TemplateArgument &Argument) {
        TemplateArgumentDepth = TemplateArgumentDepth + 1;
        const bool Result = Base::TraverseTemplateArgument(Argument);
        TemplateArgumentDepth = TemplateArgumentDepth - 1;
        return Result;
    }

    bool TraverseCXXTryStmt(CXXTryStmt *Try) {
        const unsigned Region = ++NextRegion;
        std::string Types;
        for (unsigned Index = 0; Index < (*Try).getNumHandlers(); ++Index) {
            const CXXCatchStmt *Handler = (*Try).getHandler(Index);
            if (!Types.empty()) {
                Types += '|';
            }
            Types += F.typeName((*Handler).getCaughtType());
            F.bases((*Handler).getCaughtType());
        }
        F.out() << "K\t" << Id << '\t' << Region << '\t' << current() << '\t' << Types << '\n';
        Regions.push_back(Region);
        TraverseStmt((*Try).getTryBlock());
        Regions.pop_back();
        for (unsigned Index = 0; Index < (*Try).getNumHandlers(); ++Index) {
            CXXCatchStmt *Handler = (*Try).getHandler(Index);
            HandlerTypes.push_back(F.typeName((*Handler).getCaughtType()));
            HandlerRegions.push_back(Region);
            TraverseStmt((*Handler).getHandlerBlock());
            HandlerRegions.pop_back();
            HandlerTypes.pop_back();
        }
        return true;
    }

    bool VisitCXXThrowExpr(CXXThrowExpr *Throw) {
        if (const Expr *Thrown = (*Throw).getSubExpr()) {
            // typeName and bases take a null or dependent type as "...".
            F.out() << "T\t" << Id << '\t' << current() << '\t' << F.typeName((*Thrown).getType()) << '\n';
            F.bases((*Thrown).getType());
        } else {
            // A rethrow in catch (...) rethrows what reached that try's
            // handlers: ^R names the region, so the gate passes on those
            // types instead of "any type".
            std::string Rethrown = HandlerTypes.empty() ? std::string("...") : HandlerTypes.back();
            if (!HandlerTypes.empty() && Rethrown == "...") {
                Rethrown = "^" + std::to_string(HandlerRegions.back());
            }
            F.out() << "T\t" << Id << '\t' << current() << '\t' << Rethrown << '\n';
        }
        return true;
    }

    // Follow the statically selected declaration only. Dynamic dispatch,
    // Objective-C exceptions and foreign frameworks remain outside G-EXC-1.
    bool VisitObjCMessageExpr(ObjCMessageExpr *Message) {
        const std::string To = F.methodId((*Message).getMethodDecl());
        if (!To.empty()) {
            F.out() << "C\t" << Id << '\t' << current() << '\t' << To << '\n';
        }
        return true;
    }

    bool VisitCallExpr(CallExpr *Call) {
        if (const Expr *Callee = (*Call).getCallee()) {
            Callees.insert((*Callee).IgnoreParenImpCasts());
        }
        const FunctionDecl *Target = (*Call).getDirectCallee();
        if (Target != nullptr) {
            passedNames(Call, Target);
        }
        if (Target == nullptr) {
            // A call through a pointer or a member pointer reaches what the
            // pointer holds: functions whose name was taken at run time (A
            // records, followed from the taker) and table entries of the same
            // signature (X here, P where the table is). A call the compiler
            // could not resolve (a dependent or invalid callee) may throw anything.
            const Expr *Callee = (*Call).getCallee();
            if (Callee == nullptr || (*Callee).getType().isNull() || (*Callee).isTypeDependent() ||
                (*Call).containsErrors()) {
                unknown();
                return true;
            }
            // A call through a noexcept pointer passes nothing on: only a
            // noexcept function converts to one, and what that function
            // throws ends there, where the graph judges it. No X then, so the
            // call does not reach the table entries of a signature that
            // ignores the exception specification.
            const QualType Pointee = pointerCallType(Callee);
            const FunctionProtoType *Prototype =
                Pointee.isNull() ? nullptr : (*Pointee.getCanonicalType()).getAs<FunctionProtoType>();
            if (Prototype != nullptr && (*Prototype).isNothrow()) {
                return true;
            }
            const std::string Signature = F.signatureOf(Pointee);
            if (!Signature.empty()) {
                F.out() << "X\t" << Id << '\t' << current() << '\t' << Signature << '\n';
            }
            return true;
        }
        if (isStdFunctionCall(Target)) {
            F.out() << "I\t" << Id << '\t' << current() << "\tstd_function\n";
            return true;
        }
        if (isUniqueCallbackCall(Target)) {
            F.out() << "I\t" << Id << '\t' << current() << "\tunique_callback\n";
            return true;
        }
        allocation(Target);
        call(Target);
        return true;
    }

    bool VisitCXXConstructExpr(CXXConstructExpr *Construct) {
        if ((*Construct).getConstructor() == nullptr) {
            unknown();
            return true;
        }
        call((*Construct).getConstructor());
        return true;
    }

    bool VisitCXXNewExpr(CXXNewExpr *New) {
        // No operator new resolved: an allocation that may fail like any.
        if ((*New).getOperatorNew() == nullptr) {
            F.out() << "T\t" << Id << '\t' << current() << "\tstd::bad_alloc\n";
        }
        allocation((*New).getOperatorNew());
        if (const CXXConstructExpr *Construct = (*New).getConstructExpr()) {
            call((*Construct).getConstructor());
        }
        return true;
    }

    bool VisitCXXDeleteExpr(CXXDeleteExpr *Delete) {
        call((*Delete).getOperatorDelete());
        return true;
    }

    bool VisitDeclRefExpr(DeclRefExpr *Reference) {
        const FunctionDecl *Target = dyn_cast<FunctionDecl>((*Reference).getDecl());
        if (Target == nullptr || Callees.contains(Reference) || ConstantDepth != 0 || TemplateArgumentDepth != 0) {
            return true;
        }
        const std::string To = F.idOf(Target);
        if (To.empty()) {
            return true;
        }
        const llvm::DenseMap<const DeclRefExpr *, std::string>::iterator Passed = PassedTo.find(Reference);
        if (Passed != PassedTo.end()) {
            F.out() << "G\t" << Id << '\t' << current() << '\t' << To << '\t' << (*Passed).second << '\n';
            return true;
        }
        F.out() << "A\t" << Id << '\t' << current() << '\t' << To << '\n';
        return true;
    }

    bool VisitMemberExpr(MemberExpr *Member) {
        const FunctionDecl *Target = dyn_cast<FunctionDecl>((*Member).getMemberDecl());
        if (Target == nullptr || Callees.contains(Member) || ConstantDepth != 0 || TemplateArgumentDepth != 0) {
            return true;
        }
        const std::string To = F.idOf(Target);
        if (!To.empty()) {
            F.out() << "A\t" << Id << '\t' << current() << '\t' << To << '\n';
        }
        return true;
    }

private:
    unsigned current() const { return Regions.empty() ? 0U : Regions.back(); }

    // The function names among a direct call's arguments (f, &f, a template
    // parameter substituted by one): written as G, with the callee, when
    // VisitDeclRefExpr reaches them (calls are visited before their
    // arguments).
    void passedNames(const CallExpr *Call, const FunctionDecl *Target) {
        const std::string Callee = F.idOf(Target);
        if (Callee.empty()) {
            return;
        }
        for (const Expr *Argument : (*Call).arguments()) {
            const DeclRefExpr *Named = namedFunction(Argument);
            if (Named != nullptr) {
                PassedTo[Named] = Callee;
                continue;
            }
            handedCallable(Argument, Callee);
        }
    }

    // A callable object handed to a direct call (a gate's target such as
    // call_object_relaying("site", open)): one H record per call operator of
    // its class, instantiated ones of a call operator template included.
    void handedCallable(const Expr *Argument, const std::string &Callee) {
        if (Argument == nullptr) {
            return;
        }
        const Expr *Bare = (*Argument).IgnoreParenImpCasts();
        const QualType Type = (*Bare).getType();
        if (Type.isNull() || (*Bare).isTypeDependent()) {
            return;
        }
        const CXXRecordDecl *Record = (*Type.getNonReferenceType()).getAsCXXRecordDecl();
        if (Record == nullptr || !(*Record).hasDefinition()) {
            return;
        }
        Record = (*Record).getDefinition();
        for (const Decl *Member : (*Record).decls()) {
            if (const CXXMethodDecl *Method = dyn_cast<CXXMethodDecl>(Member)) {
                if ((*Method).getOverloadedOperator() == OO_Call) {
                    handed(Method, Callee);
                }
            } else if (const FunctionTemplateDecl *Template = dyn_cast<FunctionTemplateDecl>(Member)) {
                const FunctionDecl *Pattern = (*Template).getTemplatedDecl();
                if (Pattern == nullptr || (*Pattern).getOverloadedOperator() != OO_Call) {
                    continue;
                }
                for (const FunctionDecl *Specialization : (*Template).specializations()) {
                    handed(Specialization, Callee);
                }
            }
        }
    }

    void handed(const FunctionDecl *Target, const std::string &Callee) {
        const std::string To = F.idOf(Target);
        if (!To.empty()) {
            F.out() << "H\t" << Id << '\t' << current() << '\t' << To << '\t' << Callee << '\n';
        }
    }

    static const DeclRefExpr *namedFunction(const Expr *Argument) {
        const Expr *Current = Argument;
        while (Current != nullptr) {
            Current = (*Current).IgnoreParenImpCasts();
            if (const SubstNonTypeTemplateParmExpr *Substituted = dyn_cast<SubstNonTypeTemplateParmExpr>(Current)) {
                Current = (*Substituted).getReplacement();
                continue;
            }
            if (const UnaryOperator *Unary = dyn_cast<UnaryOperator>(Current)) {
                if ((*Unary).getOpcode() != UO_AddrOf) {
                    return nullptr;
                }
                Current = (*Unary).getSubExpr();
                continue;
            }
            if (const MaterializeTemporaryExpr *Materialized = dyn_cast<MaterializeTemporaryExpr>(Current)) {
                Current = (*Materialized).getSubExpr();
                continue;
            }
            const DeclRefExpr *Reference = dyn_cast<DeclRefExpr>(Current);
            if (Reference == nullptr || !isa<FunctionDecl>((*Reference).getDecl())) {
                return nullptr;
            }
            return Reference;
        }
        return nullptr;
    }

    // A call to a function with no id (no USR) is not dropped: it may throw anything.
    void call(const FunctionDecl *Target) {
        if (Target == nullptr) {
            return;
        }
        const std::string To = F.idOf(Target);
        if (!To.empty()) {
            F.out() << "C\t" << Id << '\t' << current() << '\t' << To << '\n';
        } else {
            unknown();
        }
    }

    // A site whose target or type cannot be resolved: conservatively, any type may leave it.
    void unknown() { F.out() << "T\t" << Id << '\t' << current() << "\t...\n"; }

    // The replaceable operator new (not its nothrow form) and the builtin
    // libc++ reaches it through throw std::bad_alloc without a body here.
    void allocation(const FunctionDecl *Target) {
        if (Target == nullptr) {
            return;
        }
        const bool Builtin = (*Target).getBuiltinID() == Builtin::BI__builtin_operator_new;
        const bool Replaceable = (*Target).isReplaceableGlobalAllocationFunction() &&
                                 ((*Target).getOverloadedOperator() == OO_New ||
                                  (*Target).getOverloadedOperator() == OO_Array_New);
        const QualType TargetType = (*Target).getType();
        const FunctionProtoType *Prototype = TargetType.isNull() ? nullptr : (*TargetType).getAs<FunctionProtoType>();
        const bool Nothrow = Prototype != nullptr && (*Prototype).isNothrow();
        if ((Builtin || Replaceable) && !Nothrow) {
            F.out() << "T\t" << Id << '\t' << current() << "\tstd::bad_alloc\n";
        }
    }

    Facts &F;
    std::string Id;
    std::vector<unsigned> Regions;
    std::vector<std::string> HandlerTypes;
    std::vector<unsigned> HandlerRegions;
    llvm::DenseSet<const Expr *> Callees;
    llvm::DenseMap<const DeclRefExpr *, std::string> PassedTo;
    unsigned NextRegion = 0;
    unsigned ConstantDepth = 0;
    unsigned TemplateArgumentDepth = 0;
};

// A constant initializer: every function it names (not one it calls while
// being evaluated) is a table entry.
class TableWalker : public RecursiveASTVisitor<TableWalker> {
public:
    explicit TableWalker(Facts &Out) : F(Out) {}

    bool shouldVisitImplicitCode() const { return true; }

    bool VisitCallExpr(CallExpr *Call) {
        if (const Expr *Callee = (*Call).getCallee()) {
            Callees.insert((*Callee).IgnoreParenImpCasts());
        }
        return true;
    }

    bool VisitDeclRefExpr(DeclRefExpr *Reference) {
        if (!Callees.contains(Reference)) {
            F.tableEntry(dyn_cast<FunctionDecl>((*Reference).getDecl()));
        }
        return true;
    }

    bool VisitMemberExpr(MemberExpr *Member) {
        if (!Callees.contains(Member)) {
            F.tableEntry(dyn_cast<FunctionDecl>((*Member).getMemberDecl()));
        }
        return true;
    }

    // A lambda in a table converts to a function pointer; its body is the
    // call operator's, written by the unit visitor.
    bool TraverseLambdaExpr(LambdaExpr *Lambda) {
        F.tableEntry((*Lambda).getCallOperator(), false);
        return true;
    }

private:
    Facts &F;
    llvm::DenseSet<const Expr *> Callees;
};

class UnitVisitor : public RecursiveASTVisitor<UnitVisitor> {
public:
    explicit UnitVisitor(Facts &Out) : F(Out) {}

    bool shouldVisitTemplateInstantiations() const { return true; }
    bool shouldVisitImplicitCode() const { return true; }
    bool shouldVisitLambdaBody() const { return true; }

    // Objective-C++ method bodies are not FunctionDecls. Walk the C++
    // expressions inside them with the same try-region accounting.
    bool VisitObjCMethodDecl(ObjCMethodDecl *Method) {
        if (!(*Method).hasBody() || (*Method).isInvalidDecl() || (*Method).getBody() == nullptr) {
            return true;
        }
        const std::string Id = F.methodId(Method);
        if (Id.empty() || !Written.insert((*Method).getCanonicalDecl()).second) {
            return true;
        }
        F.out() << "N\t" << Id << "\t0\t" << F.fileOf((*Method).getLocation()) << '\t'
                << F.SM.getExpansionLineNumber((*Method).getLocation()) << '\t'
                << clean((*Method).getQualifiedNameAsString()) << '\n';
        BodyWalker Walker(F, Id);
        Walker.TraverseStmt((*Method).getBody());
        return true;
    }

    bool VisitFunctionDecl(FunctionDecl *Function) {
        if (const CXXMethodDecl *Method = dyn_cast<CXXMethodDecl>(Function)) {
            overrides(Method);
        }
        if (!(*Function).doesThisDeclarationHaveABody() || (*Function).isDependentContext()) {
            return true;
        }
        if ((*Function).isInvalidDecl() || (*Function).getBody() == nullptr) {
            return true;
        }
        const std::string Id = F.idOf(Function);
        if (Id.empty() || !Written.insert((*Function).getCanonicalDecl()).second) {
            return true;
        }
        const QualType FunctionType = (*Function).getType();
        const FunctionProtoType *Prototype = FunctionType.isNull() ? nullptr : (*FunctionType).getAs<FunctionProtoType>();
        const char *Noexcept = "0"; // no prototype: assumed to throw
        if (Prototype != nullptr) {
            const ExceptionSpecificationType Specification = (*Prototype).getExceptionSpecType();
            if (isa<CXXDestructorDecl>(Function) &&
                (Specification == EST_Unevaluated || Specification == EST_Uninstantiated)) {
                Noexcept = "d";
            } else if ((*Prototype).canThrow() == CT_Cannot) {
                Noexcept = "1";
            }
        }
        F.out() << "N\t" << Id << '\t' << Noexcept << '\t' << F.fileOf((*Function).getLocation()) << '\t'
                << F.SM.getExpansionLineNumber((*Function).getLocation()) << '\t'
                << clean((*Function).getQualifiedNameAsString()) << '\n';
        BodyWalker Walker(F, Id);
        if (const CXXConstructorDecl *Constructor = dyn_cast<CXXConstructorDecl>(Function)) {
            for (const CXXCtorInitializer *Init : (*Constructor).inits()) {
                if ((*Init).getInit() != nullptr) {
                    Walker.TraverseStmt((*Init).getInit());
                }
            }
        }
        Walker.TraverseStmt((*Function).getBody());
        return true;
    }

    // A static or constexpr table, at namespace or class scope or inside a
    // body: the functions it names are table entries (P).
    bool VisitVarDecl(VarDecl *Var) {
        if (!constantInitializer(Var) || (*Var).isInvalidDecl()) {
            return true;
        }
        const DeclContext *Context = (*Var).getDeclContext();
        if ((Context != nullptr && (*Context).isDependentContext()) || (*(*Var).getInit()).isValueDependent()) {
            return true;
        }
        TableWalker Walker(F);
        Walker.TraverseStmt((*Var).getInit());
        return true;
    }

    // A lambda's call operator, which the traversal reaches only as the
    // lambda's body.
    bool VisitLambdaExpr(LambdaExpr *Lambda) {
        if (CXXMethodDecl *Operator = (*Lambda).getCallOperator()) {
            VisitFunctionDecl(Operator);
        }
        return true;
    }

private:
    void overrides(const CXXMethodDecl *Method) {
        if (!(*Method).isVirtual() || !OverridesWritten.insert((*Method).getCanonicalDecl()).second) {
            return;
        }
        const std::string Id = F.idOf(Method);
        if (Id.empty()) {
            return;
        }
        for (const CXXMethodDecl *Overridden : (*Method).overridden_methods()) {
            const std::string Base = F.idOf(Overridden);
            if (!Base.empty()) {
                F.out() << "O\t" << Base << '\t' << Id << '\n';
            }
        }
    }

    Facts &F;
    llvm::DenseSet<const Decl *> Written;
    llvm::DenseSet<const Decl *> OverridesWritten;
};

class Consumer : public ASTConsumer {
public:
    explicit Consumer(std::unique_ptr<llvm::raw_fd_ostream> Stream) : Stream(std::move(Stream)) {}

    void HandleTranslationUnit(ASTContext &Context) override {
        // C and Objective-C have no exceptions: no edges, an empty facts file.
        if (Context.getLangOpts().CPlusPlus) {
            Facts Out(Context, *Stream);
            UnitVisitor Visitor(Out);
            Visitor.TraverseDecl(Context.getTranslationUnitDecl());
        }
        *Stream << "END\n";
        (*Stream).flush();
    }

private:
    std::unique_ptr<llvm::raw_fd_ostream> Stream;
};

class Action : public ASTFrontendAction {
public:
    std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance &, StringRef) override {
        std::error_code Error;
        std::unique_ptr<llvm::raw_fd_ostream> Stream = std::make_unique<llvm::raw_fd_ostream>(OutPath, Error);
        if (Error) {
            llvm::errs() << "exception_facts: " << Error.message() << "\n";
            exit(2);
        }
        return std::make_unique<Consumer>(std::move(Stream));
    }
};

// Whether `Argument` names a plugin for the compiler (see the head comment).
bool plugin_argument(const std::string &Argument) {
    const llvm::StringRef Text(Argument);
    const bool Result = Text.starts_with("-fplugin=") || Text.starts_with("-fplugin-arg-") ||
                        Text.starts_with("-fpass-plugin=") || Text.starts_with("/clang:-fplugin");
    return Result;
}

// The unit's compile command as this tool parses it (see the head comment).
tooling::CommandLineArguments adjust_command(const tooling::CommandLineArguments &Arguments, StringRef) {
    tooling::CommandLineArguments Result;
    for (std::size_t Index = 0; Index < Arguments.size(); ++Index) {
        const std::string &Argument = Arguments[Index];
        const llvm::StringRef Text(Argument);
        if (plugin_argument(Argument) || Text.starts_with("-Werror")) {
            continue;
        }
        // -Xclang -load -Xclang <plugin>, -Xclang -add-plugin -Xclang <name>, -Xclang -plugin-arg-<name> -Xclang <value>
        if (Argument == "-Xclang" && Index + 1 < Arguments.size()) {
            const llvm::StringRef Next(Arguments[Index + 1]);
            if (Next == "-load" || Next == "-add-plugin" || Next == "-plugin" || Next.starts_with("-plugin-arg-")) {
                Index += 3; // the pair and its -Xclang <value>
                continue;
            }
        }
        Result.push_back(Argument);
    }
    // A launcher recorded before the compiler (ccache): the compiler is the command.
    if (!Result.empty() && llvm::sys::path::stem(Result[0]) == "ccache") {
        Result.erase(Result.begin());
    }
#ifdef EXCEPTION_FACTS_RESOURCE_DIR
    Result.push_back(std::string("-resource-dir=") + EXCEPTION_FACTS_RESOURCE_DIR);
#endif
    Result.push_back("-w");
    Result.push_back("-Wno-error");
    return Result;
}

} // namespace

int main(int argc, const char **argv) {
    llvm::Expected<tooling::CommonOptionsParser> Parser = tooling::CommonOptionsParser::create(argc, argv, Category);
    if (!Parser) {
        llvm::errs() << llvm::toString(Parser.takeError()) << "\n";
        return 2;
    }
    if (!RootPath.empty()) {
        llvm::SmallString<256> Real;
        gRoot = RootPath;
        if (!llvm::sys::fs::real_path(RootPath, Real)) {
            gRoot = std::string(Real);
        }
        if (!gRoot.empty() && gRoot.back() != '/') {
            gRoot += '/';
        }
    }
    tooling::ClangTool Tool((*Parser).getCompilations(), (*Parser).getSourcePathList());
    Tool.appendArgumentsAdjuster(adjust_command);
    return Tool.run(tooling::newFrontendActionFactory<Action>().get());
}
