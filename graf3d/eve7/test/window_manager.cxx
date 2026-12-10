// @(#)root/eve7:$Id$

/*************************************************************************
 * Copyright (C) 1995-2026, Rene Brun and Fons Rademakers.               *
 * All rights reserved.                                                  *
 *                                                                       *
 * For the licensing terms see $ROOTSYS/LICENSE.                         *
 * For the list of contributors see $ROOTSYS/README/CREDITS.             *
 *************************************************************************/

// The layouts of REveWindowManager: the slot operations and the refusals,
// read back from the elements' core JSON as the clients get it.

#include "gtest/gtest.h"

#include <ROOT/REveClient.hxx>
#include <ROOT/REveManager.hxx>
#include <ROOT/REveScene.hxx>
#include <ROOT/REveViewer.hxx>
#include <ROOT/REveWindowManager.hxx>

#include <nlohmann/json.hpp>

#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace REX = ROOT::Experimental;

namespace {

nlohmann::json Core(REX::REveElement *el)
{
   REX::REveJson rj;
   el->WriteCoreJson(rj, -1);
   return nlohmann::json::parse(rj.dump());
}

/// Pack `p` and its subtree, from the core JSON of the elements.
nlohmann::json Desc(REX::REveWindowPack *p)
{
   nlohmann::json slots = nlohmann::json::array();
   for (auto c : p->RefChildren()) {
      auto s = static_cast<REX::REveWindowSlot *>(c);
      auto core = Core(s);
      nlohmann::json js = {{"Weight", core["fWeight"]}};
      if (core["fViewerId"] != 0)
         js["ViewerId"] = core["fViewerId"];
      if (s->GetPack())
         js["Pack"] = Desc(s->GetPack());
      slots.push_back(js);
   }
   return {{"Vertical", Core(p)["fVertical"]}, {"Slots", slots}};
}

/// Element ids of the slots of `p` and of its sub-packs, depth first.
std::vector<REX::ElementId_t> SlotIds(REX::REveWindowPack *p)
{
   std::vector<REX::ElementId_t> ids;
   for (auto c : p->RefChildren()) {
      ids.push_back(c->GetElementId());
      if (auto sp = static_cast<REX::REveWindowSlot *>(c)->GetPack()) {
         auto sub = SlotIds(sp);
         ids.insert(ids.end(), sub.begin(), sub.end());
      }
   }
   return ids;
}

/// The program's REveManager, with four viewers created once.
struct Eve {
   REX::REveManager *fEve;
   REX::REveViewer *fA, *fB, *fC, *fD;
};

/// The window manager without layouts, for a test to fill.
REX::REveWindowManager *EmptyWM(Eve *e = nullptr)
{
   static Eve eve = [] {
      auto m = REX::REveManager::Create();
      return Eve{m, m->SpawnNewViewer("WM A"), m->SpawnNewViewer("WM B"), m->SpawnNewViewer("WM C"),
                 m->SpawnNewViewer("WM D")};
   }();
   if (e)
      *e = eve;
   auto wm = eve.fEve->GetWindowManager();
   wm->DestroyElements();
   return wm;
}

/// `json` with the letters A, B, C, D replaced by the element ids of the viewers.
nlohmann::json WithIds(std::string json, const Eve &e)
{
   for (auto [k, v] : {std::pair{'A', e.fA}, std::pair{'B', e.fB}, std::pair{'C', e.fC}, std::pair{'D', e.fD}})
      for (auto p = json.find(k); p != std::string::npos; p = json.find(k))
         json.replace(p, 1, std::to_string(v->GetElementId()));
   return nlohmann::json::parse(json);
}

/// A change cycle in which the world accepts changes: the world gets a
/// subscriber under a connection id the web window does not have.
struct ChangeCycle {
   REX::REveManager *fEve = REX::REveManager::Create();
   ChangeCycle()
   {
      auto win = fEve->GetWebWindow();
      fEve->GetWorld()->AddSubscriber(std::make_unique<REX::REveClient>(999999u, win));
      fEve->BeginChange();
   }
   ~ChangeCycle()
   {
      fEve->EndChange();
      fEve->GetWorld()->RemoveSubscriber(999999u);
   }
};

/// Calls in this scope count as MIRs, as when a client sends them.
struct MirScope : REX::REveElement {
   MirScope(REX::REveElement *el) { SetMirContext(el); }
   ~MirScope() override { ClearMirContext(); }
};

} // namespace

TEST(REveWindowManager, NewSlotAndSetViewerById)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   auto s0 = layout->NewSlot(2);
   auto s1 = layout->NewSlot();
   EXPECT_EQ(layout->NumChildren(), 2);
   EXPECT_EQ(Core(s0)["fWeight"], 2);
   EXPECT_EQ(Core(s1)["fWeight"], 1);
   EXPECT_TRUE(s0->IsEmpty());

   s0->SetViewerById(e.fA->GetElementId());
   EXPECT_EQ(Core(s0)["fViewerId"], e.fA->GetElementId());

   // Not a viewer: refused, the slot keeps its viewer.
   s0->SetViewerById(layout->GetElementId());
   EXPECT_EQ(s0->GetViewer(), e.fA);

   // A viewer is shown once per layout: the other slot is emptied.
   s1->SetViewerById(e.fA->GetElementId());
   EXPECT_EQ(s1->GetViewer(), e.fA);
   EXPECT_EQ(Core(s0)["fViewerId"], 0);

   // In another layout the same viewer is shown again.
   auto other = wm->NewLayout("Other")->NewSlot();
   other->SetViewerById(e.fA->GetElementId());
   EXPECT_EQ(s1->GetViewer(), e.fA);
   EXPECT_EQ(other->GetViewer(), e.fA);

   s1->SetViewerById(0);
   EXPECT_TRUE(s1->IsEmpty());
}

TEST(REveWindowManager, ClearContent)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   auto s0 = layout->NewSlot();
   s0->SetViewer(e.fA);
   s0->ClearContent();
   EXPECT_TRUE(s0->IsEmpty());
   EXPECT_EQ(e.fA->GetMother(), e.fEve->GetViewers()); // the viewer stays

   auto sub = s0->MakePack(true);
   auto sub_id = sub->GetElementId(), inner_id = sub->GetSlot(0)->GetElementId();
   s0->ClearContent();
   EXPECT_TRUE(s0->IsEmpty());
   EXPECT_EQ(e.fEve->FindElementById(sub_id), nullptr);
   EXPECT_EQ(e.fEve->FindElementById(inner_id), nullptr);
}

TEST(REveWindowManager, MakePackMovesTheContentIntoTheFirstSlot)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   auto s0 = layout->NewSlot(1.5);
   s0->SetViewer(e.fA);
   auto id = s0->GetElementId();

   auto sub = s0->MakePack(true);
   ASSERT_NE(sub, nullptr);
   EXPECT_EQ(s0->GetPack(), sub);
   EXPECT_EQ(s0->GetElementId(), id);
   EXPECT_EQ(s0->GetWeight(), 1.5f);
   EXPECT_EQ(Core(s0)["fViewerId"], 0);
   auto a = std::to_string(e.fA->GetElementId());
   auto expected =
      R"({"Vertical":false,"Slots":[{"Weight":1.5,"Pack":{"Vertical":true,"Slots":[{"Weight":1,"ViewerId":)" + a +
      R"(},{"Weight":1}]}}]})";
   EXPECT_EQ(Desc(layout), nlohmann::json::parse(expected));

   // A slot with a sub-pack: the sub-pack is copied one level down, with new ids.
   auto sub_desc = Desc(sub);
   auto sub_id = sub->GetElementId();
   auto outer = s0->MakePack(false);
   ASSERT_NE(outer, nullptr);
   ASSERT_NE(outer->GetSlot(0)->GetPack(), nullptr);
   EXPECT_EQ(Desc(outer->GetSlot(0)->GetPack()), sub_desc);
   EXPECT_TRUE(outer->GetSlot(1)->IsEmpty());
   EXPECT_EQ(e.fEve->FindElementById(sub_id), nullptr);
}

TEST(REveWindowManager, DepthLimit)
{
   auto wm = EmptyWM();
   auto layout = wm->NewLayout("Deep");
   auto slot = layout->NewSlot();
   int depth = 1;
   while (auto sub = slot->MakePack(depth % 2)) {
      slot = sub->GetSlot(1);
      ++depth;
   }
   EXPECT_EQ(depth, REX::REveWindowManager::kMaxDepth);

   // Splitting a slot whose sub-pack would go below the limit is refused as well.
   auto top = layout->GetSlot(0);
   EXPECT_EQ(top->MakePack(true), nullptr);

   // A swap that would put a sub-pack below the deepest slot is refused.
   auto small = layout->NewSlot();
   small->MakePack(true);
   auto before = Desc(layout);
   small->SwapContentWith(slot->GetElementId());
   EXPECT_EQ(Desc(layout), before);
}

TEST(REveWindowManager, SwapContentWith)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   auto s0 = layout->NewSlot(), s1 = layout->NewSlot();
   s0->SetViewer(e.fA);
   auto sub = s1->MakePack(true);
   sub->GetSlot(0)->SetViewer(e.fB);
   auto sub_desc = Desc(sub);
   auto sub_id = sub->GetElementId();
   auto ids = SlotIds(layout);

   // The slots stay, the sub-pack is copied over with new ids.
   s0->SwapContentWith(s1->GetElementId());
   ASSERT_NE(s0->GetPack(), nullptr);
   EXPECT_EQ(Desc(s0->GetPack()), sub_desc);
   EXPECT_EQ(e.fEve->FindElementById(sub_id), nullptr);
   EXPECT_EQ(s1->GetViewer(), e.fA);
   EXPECT_EQ(s1->GetPack(), nullptr);
   EXPECT_EQ(s0->GetElementId(), ids[0]);
   EXPECT_EQ(s1->GetElementId(), ids[1]);
   EXPECT_EQ(Core(s0)["fSwapPartner"], s1->GetElementId());
   EXPECT_EQ(Core(s1)["fSwapPartner"], s0->GetElementId());

   // A new content clears the partner.
   s1->ClearContent();
   EXPECT_EQ(Core(s1)["fSwapPartner"], 0);

   // Refused: a slot inside the other's sub-pack, a slot of another layout, not a slot.
   auto before = Desc(layout);
   s0->SwapContentWith(s0->GetPack()->GetSlot(0)->GetElementId());
   auto foreign = wm->NewLayout("Other")->NewSlot();
   foreign->SetViewer(e.fC);
   s1->SwapContentWith(foreign->GetElementId());
   s1->SwapContentWith(layout->GetElementId());
   EXPECT_EQ(Desc(layout), before);
   EXPECT_EQ(foreign->GetViewer(), e.fC);
}

TEST(REveWindowManager, SwapStampsBothSlots)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   auto s0 = layout->NewSlot(), s1 = layout->NewSlot();
   s0->SetViewer(e.fA);
   s1->SetViewer(e.fB);
   {
      ChangeCycle cc;
      s0->SwapContentWith(s1->GetElementId());
      for (auto s : {s0, s1}) {
         EXPECT_TRUE(s->GetChangeBits() & REX::REveElement::kCBSwap);
         EXPECT_TRUE(s->GetChangeBits() & REX::REveElement::kCBCoreJson);
      }
      EXPECT_EQ(Core(s0)["fSwapPartner"], s1->GetElementId());
      EXPECT_EQ(Core(s1)["fSwapPartner"], s0->GetElementId());
      EXPECT_EQ(Core(s0)["fViewerId"], e.fB->GetElementId());
   }
   EXPECT_EQ(s0->GetChangeBits(), 0);
}

TEST(REveWindowManager, Dock)
{
   Eve e;
   // The layout: A (weight 2), B and C side by side. Each case docks C beside A.
   struct Case {
      const char *fName;
      bool fVertical, fBefore;
      const char *fExpected; // the slots of the layout, with A, B, C for the viewer ids
   };
   const Case cases[] = {
      {"along, before", false, true,
       R"([{"Weight":1,"ViewerId":C},{"Weight":1,"ViewerId":A},{"Weight":1,"ViewerId":B},{"Weight":1}])"},
      {"along, after", false, false,
       R"([{"Weight":1,"ViewerId":A},{"Weight":1,"ViewerId":C},{"Weight":1,"ViewerId":B},{"Weight":1}])"},
      {"across, before", true, true,
       R"([{"Weight":2,"Pack":{"Vertical":true,"Slots":[{"Weight":1,"ViewerId":C},{"Weight":1,"ViewerId":A}]}},{"Weight":1,"ViewerId":B},{"Weight":1}])"},
      {"across, after", true, false,
       R"([{"Weight":2,"Pack":{"Vertical":true,"Slots":[{"Weight":1,"ViewerId":A},{"Weight":1,"ViewerId":C}]}},{"Weight":1,"ViewerId":B},{"Weight":1}])"},
   };
   for (auto &c : cases) {
      auto wm = EmptyWM(&e);
      auto layout = wm->NewLayout("Main");
      auto sa = layout->NewSlot(2), sb = layout->NewSlot(), sc = layout->NewSlot();
      sa->SetViewer(e.fA);
      sb->SetViewer(e.fB);
      sc->SetViewer(e.fC);
      auto ids = SlotIds(layout);

      {
         ChangeCycle cc; // streams the stamps: an element stamped, then destroyed, would be read
         sa->Dock(e.fC->GetElementId(), c.fVertical, c.fBefore);
      }

      EXPECT_EQ(Desc(layout)["Slots"], WithIds(c.fExpected, e)) << c.fName;
      // The slots stay, the source slot is emptied.
      EXPECT_EQ(sa->GetMother(), layout) << c.fName;
      EXPECT_TRUE(sc->IsEmpty()) << c.fName;
      for (auto id : ids)
         EXPECT_NE(e.fEve->FindElementById(id), nullptr) << c.fName;
   }

   // Refused: not a viewer.
   auto wm = EmptyWM(&e);
   auto s0 = wm->NewLayout("Main")->NewSlot();
   s0->SetViewer(e.fA);
   auto before = Desc(wm->GetLayout("Main"));
   s0->Dock(s0->GetElementId(), false, false);
   EXPECT_EQ(Desc(wm->GetLayout("Main")), before);
}

TEST(REveWindowManager, DockAlongSendsTheOrder)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   auto s0 = layout->NewSlot(), s1 = layout->NewSlot();
   s0->SetViewer(e.fA);
   s1->SetViewer(e.fB);
   ChangeCycle cc;
   s1->Dock(e.fA->GetElementId(), false, true);
   auto world = cc.fEve->GetWorld();
   world->EndAcceptingChanges();
   world->StreamRepresentationChanges();
   auto hdr = nlohmann::json::parse(world->GetOutputJson())["header"];
   ASSERT_EQ(hdr["containerRays"].size(), 1u);
   EXPECT_EQ(hdr["containerRays"][0]["mother"], layout->GetElementId());
   std::vector<REX::ElementId_t> ids;
   for (auto c : layout->RefChildren())
      ids.push_back(c->GetElementId());
   EXPECT_EQ(hdr["containerRays"][0]["ids"], nlohmann::json(ids));
   EXPECT_EQ(ids.back(), s1->GetElementId());
}
TEST(REveWindowManager, NewView)
{
   Eve e;
   auto wm = EmptyWM(&e);
   wm->AddViewCreator("WM test", [] { return REX::gEve->SpawnNewViewer("WM new"); });
   EXPECT_EQ(Core(wm)["fViewCreators"], nlohmann::json::parse(R"(["WM test"])"));
   auto layout = wm->NewLayout("Main");
   auto s0 = layout->NewSlot(), s1 = layout->NewSlot();
   auto n_viewers = e.fEve->GetViewers()->NumChildren();

   // Unknown name: refused, nothing made.
   s0->NewView("WM unknown");
   EXPECT_TRUE(s0->IsEmpty());
   EXPECT_EQ(e.fEve->GetViewers()->NumChildren(), n_viewers);

   {
      ChangeCycle cc;
      s0->NewView("WM test");
      s1->NewView("WM test");
   }
   ASSERT_NE(s0->GetViewer(), nullptr);
   ASSERT_NE(s1->GetViewer(), nullptr);
   EXPECT_EQ(e.fEve->GetViewers()->NumChildren(), n_viewers + 2);
   EXPECT_EQ(s0->GetViewer()->GetMother(), e.fEve->GetViewers());
   EXPECT_EQ(s0->GetViewer()->GetName(), "WM new");
   EXPECT_EQ(s1->GetViewer()->GetName(), "WM new 2");

   s0->GetViewer()->Destroy();
   s1->GetViewer()->Destroy();
   EXPECT_TRUE(s0->IsEmpty());
}

TEST(REveWindowManager, SetWeight)
{
   auto wm = EmptyWM();
   auto s = wm->NewLayout("Main")->NewSlot();
   s->SetWeight(2.5);
   EXPECT_EQ(Core(s)["fWeight"], 2.5);
   for (float w : {-5.f, 0.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
      s->SetWeight(2.5);
      s->SetWeight(w);
      EXPECT_EQ(s->GetWeight(), 1) << w;
   }
}

TEST(REveWindowManager, DestroyedViewerEmptiesItsSlots)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto v = e.fEve->SpawnNewViewer("WM doomed");
   auto s0 = wm->NewLayout("Main")->NewSlot();
   auto s1 = wm->NewLayout("Other")->NewSlot()->MakePack(true)->GetSlot(1);
   s0->SetViewer(v);
   s1->SetViewer(v);
   v->Destroy();
   EXPECT_TRUE(s0->IsEmpty());
   EXPECT_TRUE(s1->IsEmpty());
   EXPECT_EQ(Core(s1)["fViewerId"], 0);
}

TEST(REveWindowManager, SlotIdsStayThroughEdits)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   for (int i = 0; i < 4; ++i)
      layout->NewSlot();
   auto ids = SlotIds(layout);

   layout->GetSlot(0)->SetViewer(e.fA);
   layout->GetSlot(1)->SetViewerById(e.fB->GetElementId());
   layout->GetSlot(2)->MakePack(true)->GetSlot(1)->SetViewer(e.fC);
   layout->GetSlot(0)->SwapContentWith(layout->GetSlot(2)->GetElementId());
   layout->GetSlot(3)->SetWeight(3);
   layout->GetSlot(1)->ClearContent();
   layout->SetVertical(true);

   std::vector<REX::ElementId_t> now;
   for (auto c : layout->RefChildren())
      now.push_back(c->GetElementId());
   EXPECT_EQ(now, ids);
   for (auto id : ids)
      EXPECT_NE(e.fEve->FindElementById(id), nullptr);
}

TEST(REveWindowManager, PublicModeRefusesClientEdits)
{
   Eve e;
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   auto s0 = layout->NewSlot(), s1 = layout->NewSlot();
   s0->SetViewer(e.fA);
   auto before = Desc(layout);

   e.fEve->SetHttpPublic(true);
   {
      MirScope mir(s0);
      EXPECT_EQ(layout->NewSlot(), nullptr);
      layout->SetVertical(true);
      s0->SetWeight(3);
      s1->SetViewerById(e.fB->GetElementId());
      s0->ClearContent();
      EXPECT_EQ(s0->MakePack(true), nullptr);
      s0->SwapContentWith(s1->GetElementId());
      s0->Dock(e.fB->GetElementId(), false, false);
      s1->NewView("WM test");
      wm->RemoveSlot(s1->GetElementId());
      EXPECT_EQ(wm->NewLayout("Mine"), nullptr);
      EXPECT_EQ(wm->DuplicateLayout(layout->GetElementId(), "Copy"), nullptr);
      wm->RemoveLayout(layout->GetElementId());
   }
   EXPECT_EQ(Desc(layout), before);
   EXPECT_EQ(wm->NumChildren(), 1);

   // The program itself still edits.
   s1->SetViewer(e.fB);
   EXPECT_EQ(s1->GetViewer(), e.fB);
   e.fEve->SetHttpPublic(false);
}

TEST(REveWindowManager, SeveralLayoutsAndTheDefault)
{
   Eve e;
   auto wm = EmptyWM(&e);
   EXPECT_EQ(wm->GetDefaultLayout(), nullptr);
   EXPECT_EQ(Core(wm)["fDefaultLayoutId"], 0);

   auto main = wm->NewLayout("Main");
   auto tables = wm->NewLayout("Tables");
   EXPECT_EQ(wm->GetDefaultLayout(), main);
   EXPECT_EQ(wm->NewLayout("Main"), nullptr);
   EXPECT_EQ(wm->NewLayout(""), nullptr);
   EXPECT_EQ(wm->GetLayout("Tables"), tables);

   wm->SetDefaultLayout(tables);
   EXPECT_EQ(Core(wm)["fDefaultLayoutId"], tables->GetElementId());

   main->NewSlot(2)->SetViewer(e.fA);
   main->NewSlot()->MakePack(true)->GetSlot(1)->SetViewer(e.fB);
   auto copy = wm->DuplicateLayout(main->GetElementId(), "Copy");
   ASSERT_NE(copy, nullptr);
   EXPECT_EQ(Desc(copy), Desc(main));
   EXPECT_EQ(wm->DuplicateLayout(main->GetElementId(), "Tables"), nullptr);
   EXPECT_EQ(wm->DuplicateLayout(copy->GetSlot(0)->GetElementId(), "Slot"), nullptr);

   // Editing the copy leaves the original.
   copy->GetSlot(0)->ClearContent();
   EXPECT_EQ(main->GetSlot(0)->GetViewer(), e.fA);

   auto copy_id = copy->GetElementId();
   wm->RemoveLayout(copy->GetSlot(0)->GetElementId()); // not a layout
   EXPECT_EQ(wm->GetLayout("Copy"), copy);
   wm->RemoveLayout(copy_id);
   EXPECT_EQ(wm->GetLayout("Copy"), nullptr);
   EXPECT_EQ(e.fEve->FindElementById(copy_id), nullptr);

   // The default goes: the first remaining layout becomes the default.
   wm->RemoveLayout(tables->GetElementId());
   EXPECT_EQ(wm->GetDefaultLayout(), main);
   EXPECT_EQ(Core(wm)["fDefaultLayoutId"], main->GetElementId());
}

TEST(REveWindowManager, RemoveSlot)
{
   Eve e;
   // The layout: A (weight 2), then with weight 3 a column of B and a row. The
   // row has C and, with weight 2, a row of D and an empty slot. Each case
   // removes one slot, by its path of slot indices.
   struct Case {
      const char *fName;
      std::vector<int> fPath;
      const char *fExpected; // the slots of the layout after the removal, with A to D for the viewer ids
   };
   const Case cases[] = {
      {"from the layout",
       {0},
       R"([{"Weight":3,"Pack":{"Vertical":true,"Slots":[{"Weight":1,"ViewerId":B},{"Weight":1,"Pack":{"Vertical":false,
           "Slots":[{"Weight":1,"ViewerId":C},{"Weight":2,"Pack":{"Vertical":false,"Slots":[{"Weight":1,"ViewerId":D},
           {"Weight":1}]}}]}}]}}])"},
      {"collapse, the row's slots replace the holder in a pack of the row's orientation",
       {1, 0},
       R"([{"Weight":2,"ViewerId":A},{"Weight":1,"ViewerId":C},{"Weight":2,"Pack":{"Vertical":false,
           "Slots":[{"Weight":1,"ViewerId":D},{"Weight":1}]}}])"},
      {"collapse, a sub-pack moves up into a pack of the other orientation",
       {1, 1, 0},
       R"([{"Weight":2,"ViewerId":A},{"Weight":3,"Pack":{"Vertical":true,"Slots":[{"Weight":1,"ViewerId":B},
           {"Weight":1,"Pack":{"Vertical":false,"Slots":[{"Weight":1,"ViewerId":D},{"Weight":1}]}}]}}])"},
      {"collapse, a viewer moves up",
       {1, 1, 1},
       R"([{"Weight":2,"ViewerId":A},{"Weight":3,"Pack":{"Vertical":true,"Slots":[{"Weight":1,"ViewerId":B},
           {"Weight":1,"ViewerId":C}]}}])"},
   };
   for (auto &cs : cases) {
      auto wm = EmptyWM(&e);
      auto layout = wm->NewLayout("Main");
      layout->NewSlot(2)->SetViewer(e.fA);
      auto column = layout->NewSlot(3)->MakePack(true);
      column->GetSlot(0)->SetViewer(e.fB);
      auto row = column->GetSlot(1)->MakePack(false);
      row->GetSlot(0)->SetViewer(e.fC);
      row->GetSlot(1)->SetWeight(2);
      row->GetSlot(1)->MakePack(false)->GetSlot(0)->SetViewer(e.fD);
      auto column_id = column->GetElementId();

      REX::REveWindowSlot *slot = nullptr;
      REX::REveWindowPack *pack = layout;
      for (int i : cs.fPath) {
         slot = pack->GetSlot(i);
         pack = slot->GetPack();
      }
      {
         // The stamps are streamed at the end of the cycle: an element stamped
         // and then destroyed would be read after its deletion.
         ChangeCycle cc;
         wm->RemoveSlot(slot->GetElementId());
      }
      EXPECT_EQ(Desc(layout)["Slots"], WithIds(cs.fExpected, e)) << cs.fName;
      if (cs.fPath.size() == 2) {
         EXPECT_EQ(e.fEve->FindElementById(column_id), nullptr) << cs.fName;
      }
   }

   // Refused: the last slot of a layout, not a slot.
   auto wm = EmptyWM(&e);
   auto layout = wm->NewLayout("Main");
   auto only = layout->NewSlot();
   wm->RemoveSlot(only->GetElementId());
   wm->RemoveSlot(layout->GetElementId());
   EXPECT_EQ(layout->GetSlot(0), only);
}
