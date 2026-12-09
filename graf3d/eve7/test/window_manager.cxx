// @(#)root/eve7:$Id$

/*************************************************************************
 * Copyright (C) 1995-2026, Rene Brun and Fons Rademakers.               *
 * All rights reserved.                                                  *
 *                                                                       *
 * For the licensing terms see $ROOTSYS/LICENSE.                         *
 * For the list of contributors see $ROOTSYS/README/CREDITS.             *
 *************************************************************************/

// The layout of REveWindowManager: written, read back with SetLayoutFromJson()
// as a client sends it, and kept unchanged on a layout the server refuses.

#include "gtest/gtest.h"

#include <ROOT/REveManager.hxx>
#include <ROOT/REveViewer.hxx>
#include <ROOT/REveWindowManager.hxx>

#include <nlohmann/json.hpp>

#include <string>

namespace REX = ROOT::Experimental;

namespace {

/// The layout as the window manager streams it to the clients.
nlohmann::json Layout(REX::REveWindowManager *wm)
{
   REX::REveJson rj;
   wm->WriteCoreJson(rj, -1);
   return nlohmann::json::parse(rj.dump())["Layout"];
}

/// A chain of `depth` packs, the main pack included, that ends in one viewer.
std::string Chain(int depth, REX::ElementId_t viewer_id)
{
   std::string s;
   for (int i = 1; i < depth; ++i)
      s += R"({"Vertical":false,"Items":[{"Weight":1,"Pack":)";
   s += R"({"Vertical":false,"Items":[{"Weight":1,"ViewerId":)" + std::to_string(viewer_id) + "}]}";
   for (int i = 1; i < depth; ++i)
      s += "}]}";
   return s;
}

struct Viewers {
   REX::REveViewer *fA, *fB, *fC;
};

/// Three viewers, created once: the manager and its viewers live for the whole test binary.
Viewers GetViewers()
{
   static Viewers v = [] {
      auto eve = REX::REveManager::Create();
      return Viewers{eve->SpawnNewViewer("WM A"), eve->SpawnNewViewer("WM B"), eve->SpawnNewViewer("WM C")};
   }();
   return v;
}

/// A on the left with weight 2, B and C in a column on the right.
REX::REveWindowManager *SetTwoColumns()
{
   auto v = GetViewers();
   auto wm = REX::REveManager::Create()->GetWindowManager();
   wm->ResetLayout();
   auto main = wm->GetMainPack();
   main->AddViewer(v.fA, 2);
   auto column = main->NewVerticalPack(1);
   column->AddViewer(v.fB);
   column->AddViewer(v.fC);
   return wm;
}

} // namespace

TEST(REveWindowManager, RoundTripKeepsMainPack)
{
   auto wm = SetTwoColumns();
   auto main = wm->GetMainPack();
   auto before = Layout(wm);
   ASSERT_EQ(before["Items"].size(), 2u);
   EXPECT_EQ(before["Items"][1]["Pack"]["Items"].size(), 2u);

   wm->SetLayoutFromJson(before.dump().c_str());
   EXPECT_EQ(Layout(wm), before);

   // The held main pack is the one that the layout now uses.
   EXPECT_EQ(wm->GetMainPack(), main);
   main->SetVertical();
   EXPECT_TRUE(Layout(wm)["Vertical"]);
   wm->ResetLayout();
   EXPECT_EQ(wm->GetMainPack(), main);
   EXPECT_TRUE(Layout(wm)["Items"].empty());
}

TEST(REveWindowManager, RefusedLayoutsKeepTheOldOne)
{
   auto id = GetViewers().fA->GetElementId();
   const std::string refused[] = {
      "{",                               // malformed
      "[]",                              // not an object
      R"({"Vertical":true})",            // no items
      R"({"Items":[{"ViewerId":"x"}]})", // a viewer id that is not a number
      Chain(17, id),                     // nested deeper than the limit of 16
      Chain(10000, id),                  // crashed the server with a stack overflow before the limit
   };
   for (auto &json : refused) {
      auto wm = SetTwoColumns();
      auto before = Layout(wm);
      wm->SetLayoutFromJson(json.c_str());
      EXPECT_EQ(Layout(wm), before) << json.substr(0, 80);
   }

   auto wm = SetTwoColumns();
   wm->SetLayoutFromJson(Chain(16, id).c_str());
   EXPECT_EQ(Layout(wm), nlohmann::json::parse(Chain(16, id)));
}

TEST(REveWindowManager, WeightsThatASplitterCannotUseReadAsOne)
{
   auto id = std::to_string(GetViewers().fA->GetElementId());
   for (const char *w : {"-5", "0", "1e39", "null", R"("2")"}) {
      auto wm = SetTwoColumns();
      wm->SetLayoutFromJson(
         (R"({"Vertical":false,"Items":[{"Weight":)" + std::string(w) + R"(,"ViewerId":)" + id + "}]}").c_str());
      auto items = Layout(wm)["Items"];
      ASSERT_EQ(items.size(), 1u) << w;
      EXPECT_EQ(items[0]["Weight"], 1) << w;
   }
}

TEST(REveWindowManager, RemoveViewerPrunesEmptyPacks)
{
   auto v = GetViewers();
   auto wm = SetTwoColumns();
   wm->RemoveViewer(v.fB);
   EXPECT_EQ(Layout(wm)["Items"][1]["Pack"]["Items"].size(), 1u);
   wm->RemoveViewer(v.fC);
   auto items = Layout(wm)["Items"];
   ASSERT_EQ(items.size(), 1u);
   EXPECT_EQ(items[0]["ViewerId"], v.fA->GetElementId());
}
