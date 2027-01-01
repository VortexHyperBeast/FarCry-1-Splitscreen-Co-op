
//////////////////////////////////////////////////////////////////////
//
//	Crytek Source code 
//	Copyright (c) Crytek 2001-2004
//	
//	File: GameRadar.cpp
//  Description:	In-Game radar. 
// 
//	History:
//	- December 11,2001: File Created by Lennert Schneider
//	- October	31,2003: Modified by Tiago Sousa
//	- February 2005: Modified by Marco Corbetta for SDK release
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h" 
#ifdef FC_LOCAL_COOP
#include "Coop/CoopManager.h"
#endif

#include "Game.h"
#include "XNetwork.h"
#include "XServer.h"
#include "XClient.h"
#include "UIHud.h"
#include "XPlayer.h"
#include "PlayerSystem.h"
#include "XServer.h"
#include "WeaponSystemEx.h"
#include "ScriptObjectGame.h"
#include "ScriptObjectInput.h"
#include <IEntitySystem.h>
#include "UISystem.h"
#include "ScriptObjectUI.h"

// render game radar
// notes: clean up/optimize code, lots of redundant stuff
//////////////////////////////////////////////////////////////////////////
void CXGame::DrawRadar(float x, float y, float w, float h, float fRange, INT_PTR *pRadarTextures, _SmartScriptObject *pEntities, char *pRadarObjective)
{
  // 0 - Radar
  // 1 - RadarMask
  // 2 - RadarPlayerIcon
  // 3 - RadarEnemyInRangeIcon
  // 4 - RadarEnemyOutRangeIcon
  // 5 - RadarSoundIcon
	// 6 - RadarObjectiveIcon

  // check if data ok
  if (!m_pRenderer || !pRadarTextures || !pRadarObjective)
  {
    return;
  }

  IEntity *pPlayer=GetMyPlayer();

  if (!pPlayer)
  {
    return;
  }

  // clamp minimum value
  if(fRange<10.0f) 
  {
    fRange=10.0f;
  }
  
  ICVar *pFadeAmount=0;
  if(m_pSystem && m_pSystem->GetIConsole()) 
  {
    pFadeAmount=m_pSystem->GetIConsole()->GetCVar("hud_fadeamount");
  }

  float fFadeAmount=1;
  if(pFadeAmount)
  {
     fFadeAmount=pFadeAmount->GetFVal();
  }
  
  // set render state
  m_pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
  m_pRenderer->Set2DMode(true, 800, 600);

  // radar texture id's
  INT_PTR iRadarID=pRadarTextures[0], 
      iRadarMaskID=pRadarTextures[1], 
      iPlayerIconID=pRadarTextures[2], 
      iEnemyInRangeIconID=pRadarTextures[3],
      iEnemyOutRangeIconID=pRadarTextures[4],
      iSoundIconID=pRadarTextures[5],
			iObjectiveIconID=pRadarTextures[6];

  // last radar alpha/used to mask out sound events
#ifdef FC_LOCAL_COOP
  // Splitscreen: every player's radar keeps its own smoothing (the compass
  // turned towards each view's player in turn and the icons faded between them).
  int nRadarSlot = 0;
  if (g_pCoop)
  {
    nRadarSlot = g_pCoop->GetSlotOfEntity(pPlayer->GetId());
    if (nRadarSlot < 0 || nRadarSlot >= COOP_MAX_PLAYERS)
      nRadarSlot = 0;
  }
  static float s_fLastAlpha[COOP_MAX_PLAYERS] = { 0 }, s_fLastAvgDist[COOP_MAX_PLAYERS] = { 0 };
  static float s_fCompass[COOP_MAX_PLAYERS] = { 0 }, s_fNoise[COOP_MAX_PLAYERS] = { 0 }, s_fObjSize[COOP_MAX_PLAYERS] = { 0 };
  static bool s_bCompassSet[COOP_MAX_PLAYERS] = { false };
  float &fLastAlpha = s_fLastAlpha[nRadarSlot];
  float &fLastAvgDist = s_fLastAvgDist[nRadarSlot];
#else
  static float fLastAlpha=0.0f, fLastAvgDist=0.0f;
#endif
  ITimer *pTimer=m_pSystem->GetITimer();

  float fCurrPosStep=fLastAlpha*5.0f; 

  if(fCurrPosStep>1.0f)
  {
    fCurrPosStep=1.0f;
  }

  Vec3d fMapCenter(x+w*0.5f, y+h*0.5f, 0.5f);

  // render radar/compass

  int iPx=0, iPy=0, iW=0, iH=0;
  m_pRenderer->GetViewport(&iPx, &iPy, &iW, &iH);
#ifdef FC_LOCAL_COOP
  // Splitscreen: the HUD is drawn into this player's part of the screen, so the
  // radar keeps its round shape for that size, not the whole screen's.
  bool bCoopView = g_pCoop && g_pCoop->IsRenderingViews() && CCoopManager::s_bViewportOverride &&
      CCoopManager::s_viewport.w > 0 && CCoopManager::s_viewport.h > 0;
  int iScreenW = 0, iScreenH = 0;
  CCoopManager::GetScreenSize(m_pRenderer, iScreenW, iScreenH);
  if (bCoopView)
  {
    iW = CCoopManager::s_viewport.w;
    iH = CCoopManager::s_viewport.h;
  }
#endif

  // used to scale y coordinates correctly acoording to aspect ratio
  float fScaleY=((float)iW/(float)iH)*0.75f;
  
  // get radar mask data
  float fMaskPosX=fMapCenter.x-0.5f*186.0f;
  float fMaskPosY=fMapCenter.y-(0.5f*186.0f)*fScaleY;
  float fMaskW=186.0f;
  float fMaskH=186.0f*fScaleY;

  // clear radar background alpha
  m_pRenderer->SetState(GS_BLSRC_ONE | GS_BLDST_ZERO | GS_NODEPTHTEST | GS_COLMASKONLYALPHA);
  m_pRenderer->Draw2dImage(fMaskPosX, fMaskPosY, fMaskW, fMaskH, iRadarMaskID, 0, 0.1f, 0.1f, 0, 0, 1, 1, 1, 1);

  // get radar data
  float fRadarPosX=fMapCenter.x-0.5f*130.0f;
  float fRadarPosY=fMapCenter.y-(0.5f*130.0f)*fScaleY;

  float fRadarW=130.0f;
  float fRadarH=(130.0f)*fScaleY;
  // render radar mask into alpha channel
  m_pRenderer->Draw2dImage(fRadarPosX, fRadarPosY, fRadarW, fRadarH, iRadarMaskID, 0, 1, 1, 0, 0, 1,1, 1, 1); 

  // add the radar
  m_pRenderer->SetState(GS_BLSRC_ONEMINUSDSTALPHA | GS_BLDST_DSTALPHA | GS_NODEPTHTEST);
#ifdef FC_LOCAL_COOP
  if (!s_bCompassSet[nRadarSlot])
  {
    s_bCompassSet[nRadarSlot] = true;
    s_fCompass[nRadarSlot] = pPlayer->GetAngles().z;
  }
  float &fCurrCompassAngle = s_fCompass[nRadarSlot];
#else
  static float fCurrCompassAngle=pPlayer->GetAngles().z;
#endif
  float fCurrAngle=pPlayer->GetAngles().z;
  fCurrCompassAngle+=(pPlayer->GetAngles().z-fCurrCompassAngle)*pTimer->GetFrameTime()*8.0f;    
#ifdef FC_LOCAL_COOP
  // The renderer turns 2D pictures in whole-screen pixels, and a splitscreen view
  // squeezes those pixels unevenly, so the turning map became an oval. The map is
  // drawn through a viewport with the screen's own shape instead (even scale),
  // placed in the view's bottom-left corner, at the same spot on the screen.
  if (bCoopView && iScreenW > 0 && iScreenH > 0)
  {
    const SCoopRect &rcV = CCoopManager::s_viewport;
    float fK = min((float)rcV.w / (float)iScreenW, (float)rcV.h / (float)iScreenH);
    int iSubW = (int)(iScreenW * fK), iSubH = (int)(iScreenH * fK);
    int iSubX = rcV.x, iSubY = rcV.y + rcV.h - iSubH;
    // radar centre and size in screen pixels
    float fCx = rcV.x + fMapCenter.x * rcV.w / 800.0f;
    float fCy = rcV.y + fMapCenter.y * rcV.h / 600.0f;
    float fSizePx = fRadarW * rcV.w / 800.0f;
    // the same in the sub-viewport's 800x600
    float fSubW = fSizePx * 800.0f / iSubW, fSubH = fSizePx * 600.0f / iSubH;
    float fSubX = (fCx - iSubX) * 800.0f / iSubW - fSubW * 0.5f;
    float fSubY = (fCy - iSubY) * 600.0f / iSubH - fSubH * 0.5f;
    m_pRenderer->SetViewport(iSubX, iSubY, iSubW, iSubH);
    m_pRenderer->Draw2dImage(fSubX, fSubY, fSubW, fSubH, iRadarID, 0, 1, 1, 0, fCurrCompassAngle+90.0f, fFadeAmount,fFadeAmount, fFadeAmount, 1);
    m_pRenderer->SetViewport(rcV.x, rcV.y, rcV.w, rcV.h);
  }
  else
#endif
  m_pRenderer->Draw2dImage(fRadarPosX, fRadarPosY, fRadarW, fRadarH, iRadarID, 0, 1, 1, 0, fCurrCompassAngle+90.0f, fFadeAmount,fFadeAmount, fFadeAmount, 1); 
     
  // add radar noise..
#ifdef FC_LOCAL_COOP
  float &fNoiseMove = s_fNoise[nRadarSlot];
#else
  static float fNoiseMove=0.0f;
#endif
  fNoiseMove+=pTimer->GetFrameTime()*2.0f;      
  m_pRenderer->Draw2dImage(fRadarPosX, fRadarPosY, fRadarW, fRadarH, iRadarMaskID, 0+fNoiseMove, 0, 0.1f+fNoiseMove, 1.5f, 0, 1, 1.0f, 1.0f, 1.0f);  

  // render player icon
  float fPlayerSize=16.0f;
  float fTexOffset=0.5f/fPlayerSize; 
  m_pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
  float fPlayerAlpha=(fLastAlpha<=0.6f)? 0.6f: fLastAlpha;
  m_pRenderer->Draw2dImage(fMapCenter.x-fPlayerSize*0.5f, fMapCenter.y-fPlayerSize*0.5f,
    fPlayerSize, fPlayerSize, iPlayerIconID, fTexOffset, 1-fTexOffset, 1-fTexOffset, fTexOffset, 0, fPlayerAlpha*fFadeAmount, fPlayerAlpha*fFadeAmount, fPlayerAlpha*fFadeAmount, fPlayerAlpha);   

  // get player position
  Vec3d pPlayerPos=pPlayer->GetPos();

  // draw sound-events
  CXClient *pClient=GetClient(); 
  m_pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);
  if (pClient) //&& fLastAlpha>0.0f)
  {
    TSoundList SoundList=pClient->GetSoundEventList();
        
    float fScale=(w*0.5f); ///fRange;        
    Matrix33 mtxTransformNoMove;
    mtxTransformNoMove.SetScale(Vec3(fScale , (fScale)*fScaleY, 0.0f));

    mtxTransformNoMove=mtxTransformNoMove*Matrix33::CreateRotationZ(DEG2RAD(-pPlayer->GetAngles().z));
    Matrix34 mtxTransform=mtxTransformNoMove;
    Matrix34 TransferVector;
    TransferVector.SetTranslationMat(-pPlayer->GetPos());
    mtxTransform=mtxTransform*TransferVector;

    for (TSoundListIt It=SoundList.begin();It!=SoundList.end();++It)
    {
      SSoundInfo &SoundInfo=(*It);
      if (SoundInfo.fThread==0.0f)
      {
        // only display threatening sounds
        continue;
      }

      Vec3d pPos=mtxTransform*SoundInfo.Pos;
      
      Vec3d pSoundPos=SoundInfo.Pos;
      float fCurrDist=cry_sqrtf((pPlayerPos.x-pSoundPos.x)*(pPlayerPos.x-pSoundPos.x)+(pPlayerPos.y-pSoundPos.y)*(pPlayerPos.y-pSoundPos.y)+(pPlayerPos.z-pSoundPos.z)*(pPlayerPos.z-pSoundPos.z));    

      float fRadius=fScale*SoundInfo.fRadius/fRange;
      float fPhase=SoundInfo.fTimeout/pClient->cl_sound_event_timeout->GetFVal();
      pPos.x=-pPos.x;
      float fSoundIconSize; 
      
      if(fCurrDist>fRange)  
      {
        if(fCurrDist==0.0f)
        {
          fCurrDist=1.0f;  
        }

        fSoundIconSize=20.0f*(1.0f-fPhase);
        fCurrDist=1.0f/fCurrDist;
        m_pRenderer->Draw2dImage(fMapCenter.x+pPos.x*fCurrDist-fSoundIconSize*0.5f, fMapCenter.y+pPos.y*fCurrDist-fSoundIconSize*0.5f,
                                 fSoundIconSize, fSoundIconSize, iSoundIconID, 0, 0, 1, 1, 0, fFadeAmount, fFadeAmount, fFadeAmount, fPhase);
      }
      else
      {
        fCurrDist/=15.0f; 
        if(fCurrDist<1.2f && fCurrDist>0.0f)
        {
          fCurrDist=1.2f; 
        }
        else
          if(fCurrDist==0.0f)
          {
            fCurrDist=1.0f;  
          }

        fSoundIconSize=fRadius*(1.0f-fPhase);
        fCurrDist=1.0f/fCurrDist;         
        m_pRenderer->Draw2dImage(fMapCenter.x+(pPos.x/fRange)-fSoundIconSize*0.5f*fCurrDist, fMapCenter.y+(pPos.y/fRange)-fSoundIconSize*0.5f*fCurrDist, fSoundIconSize*fCurrDist, fSoundIconSize*fCurrDist, iSoundIconID, 0, 0, 1, 1, 0, fFadeAmount, fFadeAmount, fFadeAmount, fPhase);
      }
    }
  }

  // draw players
  float PlayerZAngle=pPlayer->GetAngles().z;
  int nCount=1;
  _SmartScriptObject pEntitySO(m_pScriptSystem, true);
  _SmartScriptObject pColor(m_pScriptSystem, true);
  (*pEntities)->BeginIteration();

#ifdef FC_LOCAL_COOP
  // enemies the game's own list shows (binocular tags it leaves out are drawn after it)
  int aShownIds[256];
  int nShownIds = 0;
#endif
  // compute average distance to player, for dinamyc radar scale adjustment   
  float fAvgDist=0.0f;
  int  iTotalEntities=1;

  float fScale=(w*0.5f);
  ASSERT(fScale>0.0f);
  Matrix33 mtxTransformNoMove;
  mtxTransformNoMove.SetScale(Vec3(fScale, (fScale)*fScaleY, 0.0f));
  mtxTransformNoMove=mtxTransformNoMove*Matrix33::CreateRotationZ(DEG2RAD(-pPlayer->GetAngles().z));
  Matrix34 mtxTransform=mtxTransformNoMove; 
  Matrix34 TransferVector;
  TransferVector.SetTranslationMat(-pPlayer->GetPos());
  mtxTransform=mtxTransform*TransferVector;

  m_pRenderer->SetState(GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA | GS_NODEPTHTEST);

  // show radar objective direction
  // get radar objective position
  Vec3d pObjectivePos(0,0,0);
  int iHaveObjective= strcmp("NoObjective", pRadarObjective);
  if(iHaveObjective)
  {
    if(sscanf(pRadarObjective, "%f %f %f", &pObjectivePos.x, &pObjectivePos.y, &pObjectivePos.z)!=3)
    {
      (*pEntities)->EndIteration();
      return;
    }

    Vec3d pObjectiveScreenPos=mtxTransform*pObjectivePos;
    pObjectiveScreenPos.x=-pObjectiveScreenPos.x;// invert x due to different mapping

    // compute distance and sum values    
    float fCurrDist=cry_sqrtf((pPlayerPos.x-pObjectivePos.x)*(pPlayerPos.x-pObjectivePos.x)+(pPlayerPos.y-pObjectivePos.y)*(pPlayerPos.y-pObjectivePos.y));    

     
    float r=0.0f, g=1.0f, b=1.0f, a=1.0f;   


    if(fCurrDist>fRange)
    {
      float fPosX=pObjectiveScreenPos.x, fPosY=pObjectiveScreenPos.y; 
      float fLen=cry_sqrtf(fPosX*fPosX + fPosY*fPosY);
      if(fLen)
      {
        fPosX/=fLen;
        fPosY/=fLen;
      }

      float fOutRangeAngle=0;
      if(fPosX<0.0f) 
      {
        fOutRangeAngle=RAD2DEG(cry_acosf(fPosY));  
      }
      else
      {
        fOutRangeAngle=360.0f-RAD2DEG(cry_acosf(fPosY));   
      }  

      m_pRenderer->Draw2dImage(fMapCenter.x+fPosX*52.0f-10.0f*0.5f, fMapCenter.y+fPosY*52.0f*fScaleY-10.0f*0.5f,
        10.0f, 10.0f, iEnemyOutRangeIconID, 0, 0, 1, 1, fOutRangeAngle, r*fFadeAmount, g*fFadeAmount, b*fFadeAmount, a*0.5f);     

     }
    else
    {

      float r=0.0f, g=1.0f, b=1.0f, a=1.0f;
      fCurrDist/=15.0f; 
      if(fCurrDist<1.2f && fCurrDist>0.0f)
      {
        fCurrDist=1.2f; 
      }
      else
        if(fCurrDist==0.0f)
        {
          fCurrDist=1.0f;  
        }

        fCurrDist=1.0f/fCurrDist;

        float fVerticalDist=fabsf(pPlayerPos.z-pObjectivePos.z);
        // to distant on vertical range, must be on diferent floor/level, put icons gray
        if(fVerticalDist>fRange*0.15f) 
        {
          r*=0.5f;
          g*=0.5f;
          b*=0.5f; 
        }

#ifdef FC_LOCAL_COOP
        float &fCurrSize = s_fObjSize[nRadarSlot];
#else
        static float fCurrSize=0.0f;
#endif
        fCurrSize+=pTimer->GetFrameTime()*2.0f;
        if(fCurrSize>1.0f)
        {
          fCurrSize=0.0f;
        }        
        m_pRenderer->Draw2dImage(fMapCenter.x+(pObjectiveScreenPos.x/fRange)-10.0f*fCurrSize*0.5f, fMapCenter.y+(pObjectiveScreenPos.y/fRange)-10.0f*fCurrSize*0.5f,
          10.0f*fCurrSize, 10.0f*fCurrSize, iObjectiveIconID, 0, 0, 1, 1, 0.0f, r*a*fFadeAmount, g*a*fFadeAmount, b*a*fFadeAmount, a);  
    } 
  }

  // render entities 
  while ((*pEntities)->MoveNext())
  {
    if (!(*pEntities)->GetCurrent(*pEntitySO))
    {
      continue;
    }

    int nId;
    if (!pEntitySO->GetValue("nId", nId))
    {
      continue;
    }

    IEntity *pEntity=m_pEntitySystem->GetEntity(nId);
    if (!pEntity)
    {
      continue;
    }
#ifdef FC_LOCAL_COOP
    if (g_pCoop)
      g_pCoop->NoteGameRadarEntity((EntityId)nId);
#endif

    Vec3d Pos=mtxTransform*pEntity->GetPos();
    Pos.x=-Pos.x;// invert x due to different mapping

    float r=1.0f, g=1.0f, b=1.0f, a=1.0f;
    if (pEntitySO->GetValue("Color", *pColor))
    {
      pColor->GetValue("r", r);
      pColor->GetValue("g", g);
      pColor->GetValue("b", b);
      pColor->GetValue("a", a);
    }

    fLastAlpha=a;

    // no need to do more stuff..
    if(fLastAlpha==0.0f)
    {
      continue;
    }
#ifdef FC_LOCAL_COOP
    if (nShownIds < 256)
      aShownIds[nShownIds++] = nId;
#endif

    Matrix33 IconMatrix;
    float fAngleZ=PlayerZAngle-pEntity->GetAngles(true).z;

    if (fAngleZ<-360.0f)
    {
      fAngleZ+=360;
    }
    else
    if (fAngleZ>360.0f)
    {
      fAngleZ-=360; 
    }

      float fEnemyInRangeSize=16.0f,  // co-op: bigger and red, easy to see in a small view
        fEnemyOutRangeSize=8.0f; 

      // compute distance and sum values
      Vec3d pEntityPos=pEntity->GetPos();
      float fCurrDist=cry_sqrtf((pPlayerPos.x-pEntityPos.x)*(pPlayerPos.x-pEntityPos.x)+(pPlayerPos.y-pEntityPos.y)*(pPlayerPos.y-pEntityPos.y));    

      // skip player..
      if(fCurrDist<0.01)
      {
        continue;
      }

      // render enemy icons
      if(fCurrDist>fRange)
      {    
        if(fCurrDist==0.0f)
        {
          fCurrDist=1.0f;  
        }

        fCurrDist=1.0f/fCurrDist;

        float fPosX=Pos.x, fPosY=Pos.y; 
        float fLen=cry_sqrtf(fPosX*fPosX + fPosY*fPosY);
        if(fLen)
        {
          fPosX/=fLen;
          fPosY/=fLen;
        }

        float fOutRangeAngle=0;
        if(fPosX<0.0f) 
        {
          fOutRangeAngle=RAD2DEG(cry_acosf(fPosY));  
        }
        else
        {
          fOutRangeAngle=360.0f-RAD2DEG(cry_acosf(fPosY));   
        } 

        m_pRenderer->Draw2dImage(fMapCenter.x+Pos.x*fCurrDist*0.98f-fEnemyOutRangeSize*0.5f, fMapCenter.y+Pos.y*fCurrDist*0.98f-fEnemyOutRangeSize*0.5f,
          fEnemyOutRangeSize, fEnemyOutRangeSize, iEnemyOutRangeIconID, 0, 0, 1, 1, fOutRangeAngle, a*fFadeAmount, 0, 0, a);  
      }
      else
      {
        fCurrDist/=15.0f; 
        if(fCurrDist<1.2f && fCurrDist>0.0f)
        {
          fCurrDist=1.2f; 
        }
        else
          if(fCurrDist==0.0f)
          {
            fCurrDist=1.0f;  
          }

          fCurrDist=1.0f/fCurrDist;

          float fVerticalDist=fabsf(pPlayerPos.z-pEntityPos.z);
          // to distant on vertical range, must be on diferent floor/level, put icons gray
          if(fVerticalDist>fRange*0.15f) 
          {
            r*=0.5f;
            g*=0.5f;
            b*=0.5f; 
          }
          // tagged enemies are always red
          r=(fVerticalDist>fRange*0.15f) ? 0.6f : 1.0f; g=b=0.0f;


          m_pRenderer->Draw2dImage(fMapCenter.x+(Pos.x*0.98f/fRange)-fEnemyInRangeSize*0.5f*fCurrDist, fMapCenter.y+(Pos.y*0.98f/fRange)-fEnemyInRangeSize*0.5f*fCurrDist,
            fEnemyInRangeSize*fCurrDist, fEnemyInRangeSize*fCurrDist, iEnemyInRangeIconID, 0, 0, 1, 1, fAngleZ+180.0f, r*a*fFadeAmount, g*a*fFadeAmount, b*a*fFadeAmount, a);
      }
  }

  (*pEntities)->EndIteration();

#ifdef FC_LOCAL_COOP
  // Co-op binocular tags (CCoopManager::ScanBinocTags): every player's radar
  // shows the enemies any player marked, as the game shows its own marks:
  // a dot turned with the enemy, green while it has not found the team, red
  // once it is after a player; an arrow on the edge when out of range.
  if (g_pCoop)
  {
    g_pCoop->PruneBinocTags();
    const std::vector<EntityId> &tags = g_pCoop->GetBinocTags();
    for (size_t t = 0; t < tags.size(); t++)
    {
      int nTagId = (int)tags[t];
      bool bShown = false;
      for (int k = 0; k < nShownIds && !bShown; k++)
        bShown = (aShownIds[k] == nTagId);
      if (bShown)
        continue;
      IEntity *pEntity = m_pEntitySystem->GetEntity(tags[t]);
      if (!pEntity)
        continue;
      bool bAlert = g_pCoop->IsBinocTagAlert(tags[t]);
      float r = 1.0f, g = 0.0f, b = 0.0f, a = 1.0f;   // red whether or not it is after a player
      Vec3d Pos = mtxTransform*pEntity->GetPos();
      Pos.x = -Pos.x;
      float fAngleZ = PlayerZAngle - pEntity->GetAngles(true).z;
      Vec3d pEntityPos = pEntity->GetPos();
      float fCurrDist = cry_sqrtf((pPlayerPos.x-pEntityPos.x)*(pPlayerPos.x-pEntityPos.x)+(pPlayerPos.y-pEntityPos.y)*(pPlayerPos.y-pEntityPos.y));
      if (fCurrDist < 0.01f)
        continue;
      const float fInSize = 16.0f, fOutSize = 8.0f;
      if (fCurrDist > fRange)
      {
        fCurrDist = 1.0f/fCurrDist;
        float fPosX = Pos.x, fPosY = Pos.y;
        float fLen = cry_sqrtf(fPosX*fPosX + fPosY*fPosY);
        if (fLen)
        {
          fPosX /= fLen;
          fPosY /= fLen;
        }
        float fOutRangeAngle = (fPosX < 0.0f) ? RAD2DEG(cry_acosf(fPosY)) : 360.0f - RAD2DEG(cry_acosf(fPosY));
        m_pRenderer->Draw2dImage(fMapCenter.x+Pos.x*fCurrDist*0.98f-fOutSize*0.5f, fMapCenter.y+Pos.y*fCurrDist*0.98f-fOutSize*0.5f,
          fOutSize, fOutSize, iEnemyOutRangeIconID, 0, 0, 1, 1, fOutRangeAngle, r*fFadeAmount, g*fFadeAmount, b*fFadeAmount, a);
      }
      else
      {
        fCurrDist /= 15.0f;
        if (fCurrDist < 1.2f)
          fCurrDist = 1.2f;
        fCurrDist = 1.0f/fCurrDist;
        if (fabsf(pPlayerPos.z-pEntityPos.z) > fRange*0.15f)
        {
          r *= 0.5f; g *= 0.5f; b *= 0.5f;
        }
        m_pRenderer->Draw2dImage(fMapCenter.x+(Pos.x*0.98f/fRange)-fInSize*0.5f*fCurrDist, fMapCenter.y+(Pos.y*0.98f/fRange)-fInSize*0.5f*fCurrDist,
          fInSize*fCurrDist, fInSize*fCurrDist, iEnemyInRangeIconID, 0, 0, 1, 1, fAngleZ+180.0f, r*fFadeAmount, g*fFadeAmount, b*fFadeAmount, a);
      }
    }
  }
#endif

  // reset states 
  m_pRenderer->SetState(GS_NODEPTHTEST);  
  m_pRenderer->Set2DMode(false, 800, 600);   
}

