// @(#)root/eve7:$Id$
// Authors: Matevz Tadel & Alja Mrak-Tadel: 2026

/*************************************************************************
 * Copyright (C) 1995-2026, Rene Brun and Fons Rademakers.               *
 * All rights reserved.                                                  *
 *                                                                       *
 * For the licensing terms see $ROOTSYS/LICENSE.                         *
 * For the list of contributors see $ROOTSYS/README/CREDITS.             *
 *************************************************************************/

#include <ROOT/REveWindowManager.hxx>
#include <ROOT/REveManager.hxx>
#include <ROOT/REveViewer.hxx>
#include <ROOT/RLogger.hxx>

#include <nlohmann/json.hpp>

#include <limits>
#include <set>

using namespace ROOT::Experimental;

namespace {

/// A weight that a splitter can use: a finite number above 0, else 1.
float ValidWeight(double w)
{
   if (w > 0 && w <= std::numeric_limits<float>::max()) {
      float f = w;
      if (f > 0)
         return f;
   }
   return 1;
}

} // namespace

/** \class REveWindowPack
\ingroup REve
Container of viewers and sub-packs, arranged horizontally or vertically.
Each item has a weight that determines its relative size in the pack.

Example:
~~~ {.cpp}
   auto pack = eveMng->GetWindowManager()->GetMainPack();  // horizontal
   pack->AddViewer(view3D, 2);
   auto column = pack->NewVerticalPack(1);
   column->AddViewer(rphiView);
   column->AddViewer(rhoZView);
~~~
*/

////////////////////////////////////////////////////////////////////////////////
/// Notify clients that the layout has changed.

void REveWindowPack::LayoutChanged()
{
   fManager->StampObjProps();
}

////////////////////////////////////////////////////////////////////////////////
/// Create a new sub-pack with given orientation and append it to this pack.
/// The layout owns the sub-pack. The returned pointer is valid until the next
/// layout change that rebuilds the packs: SetLayoutFromJson(), which a client
/// calls whenever a user moves a view or a divider, ResetLayout(), or the
/// destruction of the last viewer in the sub-pack. The main pack from
/// REveWindowManager::GetMainPack() stays valid.

REveWindowPack *REveWindowPack::NewPack(EOrientation o, float weight)
{
   Item item;
   item.fPack = std::make_unique<REveWindowPack>(fManager, o);
   item.fWeight = ValidWeight(weight);
   fItems.push_back(std::move(item));
   LayoutChanged();
   return fItems.back().fPack.get();
}

////////////////////////////////////////////////////////////////////////////////
/// Append viewer to this pack. A viewer can be shown only once, so it is
/// removed from its previous position in the layout, if any.

void REveWindowPack::AddViewer(REveViewer *v, float weight)
{
   static const REveException eh("REveWindowPack::AddViewer ");

   if (!v)
      throw eh + "viewer is null.";

   // No pruning: the caller may fill a pack that the move leaves empty.
   fManager->GetMainPack()->RemoveViewerRecursively(v, false);

   Item item;
   item.fViewer = v;
   item.fWeight = ValidWeight(weight);
   fItems.push_back(std::move(item));
   LayoutChanged();
}

////////////////////////////////////////////////////////////////////////////////
/// Set orientation of the pack.

void REveWindowPack::SetOrientation(EOrientation o)
{
   if (o == fOrientation)
      return;
   fOrientation = o;
   LayoutChanged();
}

////////////////////////////////////////////////////////////////////////////////
/// Remove all items from the pack.

void REveWindowPack::Clear()
{
   fItems.clear();
   LayoutChanged();
}

////////////////////////////////////////////////////////////////////////////////
/// Remove viewer from this pack and its sub-packs. Returns true if found.
/// With `prune`, a sub-pack that the removal leaves empty is removed too.

bool REveWindowPack::RemoveViewerRecursively(REveViewer *v, bool prune)
{
   for (auto i = fItems.begin(); i != fItems.end(); ++i) {
      if (i->fViewer == v) {
         fItems.erase(i);
         return true;
      }
      if (i->fPack && i->fPack->RemoveViewerRecursively(v, prune)) {
         if (prune && i->fPack->IsEmpty())
            fItems.erase(i);
         return true;
      }
   }
   return false;
}

////////////////////////////////////////////////////////////////////////////////
/// Write pack description, including sub-packs.

void REveWindowPack::WriteJson(REveJson &j) const
{
   j["Vertical"] = IsVertical();
   REveJson &items = j["Items"] = REveJson::array();
   for (auto &item : fItems) {
      // Built in place: a copy of each item would copy its whole subtree.
      REveJson &ji = items.emplace_back(REveJson::object());
      ji["Weight"] = item.fWeight;
      if (item.fViewer) {
         ji["ViewerId"] = item.fViewer->GetElementId();
      } else {
         item.fPack->WriteJson(ji["Pack"]);
      }
   }
}

////////////////////////////////////////////////////////////////////////////////
/// Reader of a pack description written by WriteJson(). REveJson only writes,
/// so the reader parses with nlohmann, which stays out of the header.

struct REveWindowPack::JsonReader {
   /// Packs nested deeper are refused, the main pack is at depth 1. The limit
   /// bounds the recursion of reading, writing and streaming a client's layout.
   static constexpr int kMaxDepth = 16;

   std::set<REveViewer *> fPlaced; ///< viewers placed so far, a viewer is shown once

   void Read(REveWindowPack &p, const nlohmann::json &j, int depth);
};

////////////////////////////////////////////////////////////////////////////////
/// Read pack description into `p`, at nesting depth `depth`, replacing its items.
/// Unknown viewers and viewers already placed are skipped, as are
/// sub-packs that end up empty. Throws REveException on a pack deeper than kMaxDepth.

void REveWindowPack::JsonReader::Read(REveWindowPack &p, const nlohmann::json &j, int depth)
{
   if (depth > kMaxDepth)
      throw REveException("packs nested deeper than ") + std::to_string(kMaxDepth);
   p.fOrientation = j.value("Vertical", false) ? kVertical : kHorizontal;
   p.fItems.clear();
   for (auto &ji : j.at("Items")) {
      Item item;
      // A missing weight, one that is not a number, such as the null that REveJson
      // writes for infinity, and one that is not finite or not above 0 are read as 1.
      auto w = ji.find("Weight");
      item.fWeight = (w != ji.end() && w->is_number()) ? ValidWeight(w->get<double>()) : 1;
      if (ji.contains("Pack")) {
         item.fPack = std::make_unique<REveWindowPack>(p.fManager, kHorizontal);
         Read(*item.fPack, ji.at("Pack"), depth + 1);
         if (item.fPack->IsEmpty())
            continue;
      } else {
         item.fViewer = dynamic_cast<REveViewer *>(gEve->FindElementById(ji.at("ViewerId").get<ElementId_t>()));
         if (!item.fViewer || !fPlaced.insert(item.fViewer).second)
            continue;
      }
      p.fItems.push_back(std::move(item));
   }
}

/** \class REveWindowManager
\ingroup REve
Describes nesting of viewers in the main area of the web client, to the right
of the summary view. The layout is a tree of REveWindowPack objects, the
top-level one is the main pack.

Viewers that are not placed in the layout are appended to the main pack on the
client. If the main pack is empty, the client uses its default layout: the first
viewer on the left and the rest stacked vertically on the right.
*/

////////////////////////////////////////////////////////////////////////////////
/// Constructor.

REveWindowManager::REveWindowManager(const std::string &n, const std::string &t)
   : REveElement(n, t), fMainPack(std::make_unique<REveWindowPack>(this, REveWindowPack::kHorizontal))
{
}

////////////////////////////////////////////////////////////////////////////////
/// Destructor.

REveWindowManager::~REveWindowManager() {}

////////////////////////////////////////////////////////////////////////////////
/// Clear the layout, client falls back to the default one.

void REveWindowManager::ResetLayout()
{
   // The main pack object is kept, so that a pointer from GetMainPack() stays valid.
   fMainPack->fItems.clear();
   fMainPack->fOrientation = REveWindowPack::kHorizontal;
   StampObjProps();
}

////////////////////////////////////////////////////////////////////////////////
/// Remove viewer from the layout, and the sub-packs that the removal leaves empty.
/// Called from viewer destructor.

void REveWindowManager::RemoveViewer(REveViewer *v)
{
   if (fMainPack->RemoveViewerRecursively(v, true))
      StampObjProps();
}

////////////////////////////////////////////////////////////////////////////////
/// Replace the layout with one in the JSON format that is streamed to clients.
/// Called from the client when the user rearranges viewers, so that the layout
/// is kept on page reload and shared by all clients.

void REveWindowManager::SetLayoutFromJson(const char *json)
{
   REveWindowPack pack(this, REveWindowPack::kHorizontal);
   try {
      REveWindowPack::JsonReader reader;
      reader.Read(pack, nlohmann::json::parse(json), 1);
   } catch (std::exception &e) {
      R__LOG_ERROR(REveLog()) << "REveWindowManager::SetLayoutFromJson " << e.what() << ", layout unchanged";
      return;
   }
   // The main pack object is kept, so that a pointer from GetMainPack() stays valid.
   fMainPack->fOrientation = pack.fOrientation;
   fMainPack->fItems = std::move(pack.fItems);
   StampObjProps();
}

////////////////////////////////////////////////////////////////////////////////
/// Stream the layout.
/// Virtual from REveElement.

Int_t REveWindowManager::WriteCoreJson(REveJson &j, Int_t rnr_offset)
{
   fMainPack->WriteJson(j["Layout"]);
   j["UT_PostStream"] = "UT_WindowManagerUpdate";

   return REveElement::WriteCoreJson(j, rnr_offset);
}
