package tagame.controls
{
   import com.greensock.TweenMax;
   import flash.display.MovieClip;
   import flash.events.Event;
   import flash.events.IOErrorEvent;
   import flash.events.SecurityErrorEvent;
   import flash.events.TimerEvent;
   import flash.geom.ColorTransform;
   import flash.net.URLLoader;
   import flash.net.URLRequest;
   import flash.text.TextField;
   import flash.text.TextFormat;
   import flash.utils.Timer;
   import flash.utils.clearTimeout;
   import flash.utils.setTimeout;
   import projectx.controls.SimpleLabel;
   import projectx.style.UIStyle;
   import projectx.utils.ColorUtils;
   import projectx.utils.StringUtils;
   import scaleform.gfx.TextFieldEx;
   import tagame.api.EVisibleMMRPreference;
   import tagame.api.EndRoundSounds;
   import tagame.api.Features;
   import tagame.api.GameEvent;
   import tagame.api.LocalPlayer;
   import tagame.api.PlayerInfo;
   import tagame.api.PlayerInfoRow;
   import tagame.api.TeamInfoRow;
   import tagame.constants.GameState;
   import tagame.constants.MatchType;
   import tagame.constants.Rankings;
   import tagame.core.TAGameShellInstance;
   import tagame.data.PlayerScoreboardData;
   import tagame.managers.ClubsManager;
   import tagame.managers.PlayerTitleStyleManager;
   import tagame.managers.TeamStyleManager;
   
   public class ScoreboardRenderer extends MovieClip
   {
      
      private static const COLOR_NORMAL:ColorTransform = new ColorTransform();
      
      private static const CONNECTION_STRENGTH_COLORS:Array = [new ColorTransform(1,1,1,1,255,0,0,0),new ColorTransform(1,1,1,1,255,103,0,0),new ColorTransform(1,1,1,1,255,248,0,0),new ColorTransform(1,1,1,1,137,255,0,0)];
      
      private static const CONNECTION_QUALITY_COLORS:Array = [new ColorTransform(1,1,1,1,255,0,0,0),new ColorTransform(1,1,1,1,255,103,0,0)];
      
      private const s_partyIconBuffer:int = 35;
      
      private const s_mvpIconBuffer:int = 20;
      
      private const s_skillIconBuffer:int = 35;
      
      public var mvpIcon:MovieClip;
      
      public var readyIcon:MovieClip;
      
      public var partyIcon:MovieClip;
      
      public var partyUpIcon:MovieClip;
      
      public var speakingIcon:MovieClip;
      
      public var backgroundStrip:MovieClip;
      
      public var playerAvatar:PlayerAvatar;
      
      public var pingLabel:SimpleLabel;
      
      public var playerNameTextField:TextField;
      
      public var xpRankTextField:TextField;
      
      public var rankIcon:IconCompetitiveRankAnimated;
      
      public var viralBorder:MovieClip;
      
      public var stat1TextField:*;
      
      public var stat2TextField:*;
      
      public var stat3TextField:*;
      
      public var stat4TextField:*;
      
      public var stat5TextField:TextField;
      
      public var mmrLabel:SimpleLabel;
      
      private var m_playerData:PlayerScoreboardData;
      
      private var m_isMvp:Boolean;
      
      private var m_isLocalPlayer:Boolean;
      
      private var m_disconnected:Boolean;
      
      private var m_team:int = -1;
      
      private var m_teamStyle:UIStyle;
      
      private var m_connectionStrength:int = 0;
      
      private var m_worstQuality:int = 0;
      
      private var m_rankChangeAnimTimeout:uint;
      
      private var m_rankChangeTime:int = 1200;
      
      private var m_skillTier:int;
      
      private var m_bInitSpeaking:Boolean = false;
      
      private var m_bInitConnectionIndicator:Boolean = false;
      
      private var m_mvpTimer:Timer = new Timer(1750,1);
      
      private var m_initPlayerNamPosY:Number;
      
      private var m_initAvatarPosX:Number;
      
      private var m_teamInfoRow:TeamInfoRow;
      
      private var m_clubTag:String;
      
      private var m_partyId:String;
      
      private var m_stayAsPartyStatus:Boolean;
      
      private var m_statsTextFields:Array;
      
      private var m_numStatTextFields:int;

      private var m_rankPrefix:String = "";

      private var m_rankPrefixName:String = "";

      private var m_rankPrefixLoader:URLLoader;

      private var m_rankPrefixRetry:uint;

      private var m_rankPrefixAttempts:int = 0;
      
      public function ScoreboardRenderer()
      {
         var _loc1_:TextField = null;
         super();
         this.readyIcon.visible = this.partyIcon.visible = this.speakingIcon.visible = this.mvpIcon.visible = this.partyUpIcon.visible = this.viralBorder.visible = false;
         this.mvpIcon.stop();
         this.pingLabel.stop();
         this.partyUpIcon.stop();
         this.m_initPlayerNamPosY = this.playerNameTextField.y;
         this.m_initAvatarPosX = this.playerAvatar.x;
         this.m_statsTextFields = [this.stat1TextField,this.stat2TextField,this.stat3TextField,this.stat4TextField,this.stat5TextField];
         this.m_numStatTextFields = this.m_statsTextFields.length;
         if(this.playerNameTextField)
         {
            TextFieldEx.setVerticalAlign(this.playerNameTextField,TextFieldEx.VALIGN_BOTTOM);
            TextFieldEx.setTextAutoSize(this.playerNameTextField,TextFieldEx.TEXTAUTOSZ_SHRINK);
         }
         if(this.xpRankTextField)
         {
            TextFieldEx.setVerticalAlign(this.xpRankTextField,TextFieldEx.VALIGN_TOP);
            TextFieldEx.setTextAutoSize(this.xpRankTextField,TextFieldEx.TEXTAUTOSZ_SHRINK);
         }
         for each(_loc1_ in this.m_statsTextFields)
         {
            TextFieldEx.setVerticalAlign(_loc1_,TextFieldEx.VALIGN_CENTER);
            TextFieldEx.setTextAutoSize(_loc1_,TextFieldEx.TEXTAUTOSZ_SHRINK);
         }
         this.addEventListener(Event.ADDED_TO_STAGE,this.handleAddedToStage);
         this.addEventListener(Event.REMOVED_FROM_STAGE,this.handleRemovedFromStage);
      }
      
      public function setRankAnimationTimeout(param1:int) : void
      {
         this.m_rankChangeTime = param1;
      }
      
      final private function handleAddedToStage(param1:Event) : void
      {
         if(this.m_teamInfoRow)
         {
            this.m_teamInfoRow.registerOnTeamColorChanged(this.updateTeamColor);
            TeamStyleManager.getInstance().addEventListener(Event.CHANGE,this.updateTeamColor);
            this.updateTeamColor();
         }
         if(this.xpRankTextField)
         {
            PlayerTitleStyleManager.getInstance().replaceTextWithIcons(this.xpRankTextField,1.25);
         }
         this.setPing(this.m_playerData ? this.m_playerData.Ping : 0);
         LocalPlayer.registerOnVisibleMMRPreferenceChanged(this.setMMR);
         PlayerInfo.registerOnPrevSkillMMRChanged(this.setMMR);
         if(this.m_playerData && !this.m_playerData.bBotPlayer)
         {
            this.loadRankPrefix(this.m_playerData.PlayerName);
         }
      }
      
      final private function handleRemovedFromStage(param1:Event) : void
      {
         if(this.m_teamInfoRow)
         {
            this.m_teamInfoRow.unregisterCallback(this.updateTeamColor);
         }
         if(this.m_playerData)
         {
            this.handleRemoveListeners();
         }
         TeamStyleManager.getInstance().removeEventListener(Event.CHANGE,this.updateTeamColor);
         clearTimeout(this.m_rankChangeAnimTimeout);
         clearTimeout(this.m_rankPrefixRetry);
         this.cancelRankPrefixLoad();
         LocalPlayer.unregisterCallback(this.setMMR);
         PlayerInfo.unregisterCallback(this.setMMR);
      }
      
      public function setData(param1:PlayerScoreboardData) : void
      {
         var _loc3_:PlayerInfoRow = null;
         var _loc2_:Boolean = Boolean(this.m_playerData) && this.m_playerData.Id == param1.Id;
         if(_loc2_ == false && Boolean(this.m_playerData))
         {
            this.handleRemoveListeners();
         }
         this.m_playerData = param1;
         if(this.m_playerData)
         {
            if(_loc2_ == false)
            {
               this.m_rankPrefixAttempts = 0;
               this.m_rankPrefix = "";
               this.cancelRankPrefixLoad();
               clearTimeout(this.m_rankPrefixRetry);
               if(!this.m_playerData.bBotPlayer)
               {
                  this.loadRankPrefix(this.m_playerData.PlayerName);
               }
            }
            if(_loc2_ == false)
            {
               this.m_playerData.addEventListener(PlayerScoreboardData.EVENT_DATA_CHANGED,this.refreshDisplay,false,0,true);
               this.m_playerData.addEventListener(PlayerScoreboardData.EVENT_TEAM_CHANGED,this.handleTeamChanged,false,0,true);
               this.m_playerData.addEventListener(PlayerScoreboardData.EVENT_SCOREBOARD_VALUES_CHANGED,this.refreshScores,false,0,true);
               if(this.m_playerData.Id)
               {
                  _loc3_ = this.m_playerData.getPlayerInfoRow(this.m_playerData.Id);
                  _loc3_.registerOnbShowViralScoreboardVisualsChanged(this.refreshDisplay);
                  _loc3_.registerOnbShowViralAvatarVisualsChanged(this.refreshDisplay);
               }
            }
            this.refreshDisplay();
            this.refreshScores();
         }
      }
      
      final private function handleRemoveListeners() : void
      {
         if(this.m_playerData)
         {
            this.m_playerData.removeEventListener(PlayerScoreboardData.EVENT_DATA_CHANGED,this.refreshDisplay);
            this.m_playerData.removeEventListener(PlayerScoreboardData.EVENT_TEAM_CHANGED,this.handleTeamChanged);
            this.m_playerData.removeEventListener(PlayerScoreboardData.EVENT_SCOREBOARD_VALUES_CHANGED,this.refreshScores);
            this.m_playerData.removeEventListener(PlayerScoreboardData.EVENT_CONNECTION_VALUE_CHANGED,this.handleConnectionChanged);
            if(this.m_playerData.Id)
            {
               this.m_playerData.getPlayerInfoRow(this.m_playerData.Id).unregisterCallback(this.refreshDisplay);
            }
            this.m_playerData.setData("");
            this.m_playerData = null;
         }
         this.m_bInitConnectionIndicator = false;
         this.speakingIcon.visible = false;
         this.m_bInitSpeaking = false;
         this.setPing(0);
      }
      
      final private function refreshDisplay() : void
      {
         var _loc1_:Boolean = false;
         if(this.m_playerData == null)
         {
            return;
         }
         this.setLocalPlayer(this.m_playerData.bLocalPlayer);
         this.m_clubTag = this.m_playerData.clubTag;
         this.setPlayerName(this.m_playerData.PlayerName);
         this.setPlayerTitle(this.m_playerData.Title);
         this.setPartyID(this.m_playerData.PartyID);
         this.setStayAsPartyStatus(this.m_playerData.bStayAsPartyActive);
         this.setSkillIcon(this.m_playerData.SkillTier);
         this.setMVP(this.m_playerData.bMvp);
         this.setDisconnected(this.m_playerData.bDisconnected);
         this.setReady(this.m_playerData.bReady);
         this.setMMR();
         if(Features.ViralItem)
         {
            this.setViralBorder(this.m_playerData.getPlayerInfoRow(this.m_playerData.Id).bShowViralScoreboardVisuals);
         }
         if(GameEvent.EventType == "KNOCKOUT")
         {
            this.setTeam(-1);
         }
         else
         {
            this.setTeam(this.m_playerData.Team);
         }
         if(this.playerAvatar)
         {
            _loc1_ = this.m_playerData.getPlayerInfoRow(this.m_playerData.Id).bIsAnonymized;
            this.playerAvatar.setAvatarData(_loc1_ ? "" : this.m_playerData.Id,this.m_playerData.Team,this.m_playerData.bBotPlayer,this.m_playerData.bLocalPlayer,_loc1_ ? "" : this.m_playerData.Platform,this.m_playerData.getPlayerInfoRow(this.m_playerData.Id).bShowViralAvatarVisuals);
         }
         if(this.m_playerData.bBotPlayer == false)
         {
            if(this.m_bInitSpeaking == false)
            {
               this.initSpeaking();
            }
            if(this.m_bInitConnectionIndicator == false)
            {
               this.initConnectionIndicator();
            }
         }
      }
      
      final private function refreshScores() : void
      {
         var _loc4_:TextField = null;
         if(this.m_playerData == null)
         {
            return;
         }
         var _loc1_:Array = this.m_playerData.Values.split(",");
         var _loc2_:int = Math.min(this.m_numStatTextFields,_loc1_.length);
         var _loc3_:int = 0;
         while(_loc3_ < _loc2_)
         {
            _loc4_ = this.m_statsTextFields[_loc3_] as TextField;
            if(_loc4_)
            {
               _loc4_.text = _loc1_[_loc3_];
            }
            _loc3_++;
         }
      }
      
      final private function setMMR() : void
      {
         var _loc1_:Number = NaN;
         var _loc2_:Number = NaN;
         var _loc3_:Number = NaN;
         var _loc4_:String = null;
         var _loc5_:String = null;
         if(Boolean(this.m_playerData && GameEvent.bRankedMatch && GameEvent.GameState == GameState.FINISHED) && Boolean(GameEvent.MatchType != MatchType.TOURNAMENT) && (LocalPlayer.VisibleMMRPreference == EVisibleMMRPreference.VMP_EVERYWHERE || LocalPlayer.VisibleMMRPreference == EVisibleMMRPreference.VMP_INGAMEONLY))
         {
            if(this.m_playerData.bMMRWasReplicated)
            {
               _loc1_ = Rankings.convertMMR(this.m_playerData.PrevSkillMMR);
               _loc2_ = Rankings.convertMMR(this.m_playerData.SkillMMR);
               _loc3_ = _loc2_ - _loc1_;
               if(_loc3_ > 0)
               {
                  _loc4_ = "<font size=\'20\' color=\'#FFED83\'>+" + _loc3_.toString() + "   </font>";
               }
               else if(_loc3_ < 0)
               {
                  _loc4_ = "<font size=\'20\' color=\'#FE4A4A\'> " + _loc3_.toString() + "   </font>";
               }
               else
               {
                  _loc4_ = "<font size=\'20\' color=\'#FFFFFF\'>+" + "0" + "   </font>";
               }
               _loc5_ = "<font size=\'24\' color=\'#FFFFFF\'>" + _loc2_.toString() + "</font>";
               this.mmrLabel.htmlText = _loc4_ + _loc5_;
            }
            else
            {
               this.mmrLabel.htmlText = "<font size=\'24\' color=\'#FFFFFF\'>----</font>";
            }
            this.mmrLabel.visible = true;
         }
         else
         {
            this.mmrLabel.visible = false;
         }
      }
      
      final private function setReady(param1:Boolean) : void
      {
         if(this.readyIcon == null)
         {
            return;
         }
         if(param1)
         {
            if(this.readyIcon.visible == false)
            {
               this.readyIcon.visible = true;
               this.readyIcon.gotoAndPlay("animateIn");
            }
         }
         else
         {
            this.readyIcon.visible = false;
         }
      }
      
      final private function setViralBorder(param1:Boolean) : void
      {
         if(this.viralBorder == null || Features.ViralItem == false)
         {
            return;
         }
         this.viralBorder.visible = param1;
      }
      
      final private function setTeam(param1:int) : void
      {
         this.m_team = param1;
         if(this.m_teamInfoRow)
         {
            this.m_teamInfoRow.unregisterCallback(this.updateTeamColor);
            TeamStyleManager.getInstance().removeEventListener(Event.CHANGE,this.updateTeamColor);
         }
         this.m_teamInfoRow = new TeamInfoRow(param1);
         this.m_teamInfoRow.registerOnTeamColorChanged(this.updateTeamColor);
         TeamStyleManager.getInstance().addEventListener(Event.CHANGE,this.updateTeamColor);
         this.updateTeamColor();
      }
      
      final private function updateTeamColor() : void
      {
         this.m_teamStyle = TeamStyleManager.getInstance().getTeamStyle(this.m_team);
         if(this.m_teamStyle)
         {
            this.speakingIcon.transform.colorTransform = this.m_teamStyle.colorTransform;
            this.backgroundStrip.transform.colorTransform = ColorUtils.getColorTransformFromHex(this.m_teamStyle.colorTransform.color);
         }
         this.validateTextColor();
      }
      
      final private function setStayAsPartyStatus(param1:Boolean) : void
      {
         if(param1 == this.m_stayAsPartyStatus)
         {
            return;
         }
         this.m_stayAsPartyStatus = param1;
         this.updatePartyIcon();
         this.reflowUI();
      }
      
      final private function setPartyID(param1:String) : void
      {
         if(param1 == this.m_partyId)
         {
            return;
         }
         this.m_partyId = param1;
         this.updatePartyIcon();
         this.reflowUI();
      }
      
      final private function updatePartyIcon() : void
      {
         var _loc1_:Boolean = this.partyUpIcon.visible;
         this.partyUpIcon.visible = this.m_stayAsPartyStatus;
         this.partyIcon.visible = !this.partyUpIcon.visible && this.m_partyId.length > 0;
         if(this.partyUpIcon.visible)
         {
            this.partyUpIcon.gotoAndPlay(1);
         }
         else
         {
            this.partyUpIcon.gotoAndStop(1);
         }
         if(this.partyUpIcon.visible && !_loc1_)
         {
            EndRoundSounds.playSound(EndRoundSounds.NOTIFY_PARTY_UP);
         }
      }
      
      final private function initConnectionIndicator() : void
      {
         if(this.m_playerData)
         {
            this.m_playerData.addEventListener(PlayerScoreboardData.EVENT_CONNECTION_VALUE_CHANGED,this.handleConnectionChanged,false,0,true);
            this.handleConnectionChanged();
            this.m_bInitConnectionIndicator = true;
         }
      }
      
      final private function handleConnectionChanged(param1:Event = null) : void
      {
         if(this.m_playerData)
         {
            this.setPing(this.m_playerData.Ping);
            this.setConnectionQuality(this.m_playerData.WorstConnectionQualityStateBeyondLatency);
         }
      }
      
      final private function setPing(param1:int) : void
      {
         var _loc2_:int = 0;
         param1 = Math.min(param1,999);
         this.pingLabel.visible = true;
         this.pingLabel.text = String(param1);
         if(param1 > 250)
         {
            _loc2_ = 1;
         }
         else if(param1 > 200)
         {
            _loc2_ = 2;
         }
         else if(param1 > 100)
         {
            _loc2_ = 3;
         }
         else
         {
            _loc2_ = 4;
         }
         if(_loc2_ == this.m_connectionStrength)
         {
            return;
         }
         this.m_connectionStrength = _loc2_;
         this.validateConnectionIndicator();
      }
      
      final private function setConnectionQuality(param1:int) : void
      {
         if(param1 == this.m_worstQuality)
         {
            return;
         }
         this.m_worstQuality = param1;
         this.validateConnectionIndicator();
      }
      
      final private function validateConnectionIndicator() : void
      {
         if(this.m_worstQuality > 0)
         {
            this.pingLabel.gotoAndStop(this.pingLabel.totalFrames);
            this.pingLabel.transform.colorTransform = CONNECTION_QUALITY_COLORS[this.m_worstQuality - 1];
         }
         else
         {
            this.pingLabel.gotoAndStop(this.m_connectionStrength);
            this.pingLabel.transform.colorTransform = CONNECTION_STRENGTH_COLORS[this.m_connectionStrength - 1];
         }
      }
      
      private function initSpeaking() : void
      {
         if(this.m_playerData)
         {
            this.m_playerData.addEventListener(PlayerScoreboardData.EVENT_SPEAKING_CHANGED,this.handleSpeakingChanged,false,0,true);
            this.handleSpeakingChanged();
            this.m_bInitSpeaking = true;
         }
      }
      
      final private function handleSpeakingChanged(param1:Event = null) : void
      {
         if(this.m_playerData)
         {
            this.speakingIcon.visible = this.m_playerData.bSpeaking;
         }
      }
      
      final private function setMVP(param1:Boolean) : void
      {
         this.m_isMvp = param1;
         if(this.m_isMvp)
         {
            this.m_mvpTimer.addEventListener(TimerEvent.TIMER_COMPLETE,this.beginMvpAnimation,false,0,true);
            this.m_mvpTimer.start();
         }
         else if(this.mvpIcon)
         {
            this.mvpIcon.visible = false;
            this.mvpIcon.stop();
         }
         this.reflowUI();
      }
      
      final private function setPlayerName(param1:String) : void
      {
         var _loc2_:String = this.m_rankPrefixName == param1 ? this.m_rankPrefix : "";
         var _loc3_:String = "[RS test] " + _loc2_ + param1;
         this.playerNameTextField.htmlText = this.m_clubTag ? "[" + StringUtils.replaceHtmlEntities(this.m_clubTag) + "]&nbsp;" + StringUtils.replaceHtmlEntities(_loc3_) : StringUtils.replaceHtmlEntities(_loc3_);
         this.reflowUI();
      }

      final private function loadRankPrefix(param1:String) : void
      {
         if(!param1 || param1.length == 0 || !this.stage)
         {
            return;
         }
         clearTimeout(this.m_rankPrefixRetry);
         this.cancelRankPrefixLoad();
         if(this.m_rankPrefixName != param1)
         {
            this.m_rankPrefix = "";
         }
         this.m_rankPrefixName = param1;
         this.m_rankPrefixLoader = new URLLoader();
         this.m_rankPrefixLoader.addEventListener(Event.COMPLETE,this.handleRankPrefixLoaded,false,0,true);
         this.m_rankPrefixLoader.addEventListener(IOErrorEvent.IO_ERROR,this.handleRankPrefixFailed,false,0,true);
         this.m_rankPrefixLoader.addEventListener(SecurityErrorEvent.SECURITY_ERROR,this.handleRankPrefixFailed,false,0,true);
         try
         {
            this.m_rankPrefixLoader.load(new URLRequest("C:/Users/1/AppData/Local/RocketSwapRS/nameplate-transport-test.txt"));
            this.m_rankPrefixRetry = setTimeout(this.loadRankPrefix,5000,this.m_rankPrefixName);
         }
         catch(error:Error)
         {
            this.handleRankPrefixFailed(null);
            this.m_rankPrefix = "[" + error.message + "] ";
            this.setPlayerName(this.m_playerData.PlayerName);
         }
      }

      final private function cancelRankPrefixLoad() : void
      {
         if(this.m_rankPrefixLoader)
         {
            this.m_rankPrefixLoader.removeEventListener(Event.COMPLETE,this.handleRankPrefixLoaded);
            this.m_rankPrefixLoader.removeEventListener(IOErrorEvent.IO_ERROR,this.handleRankPrefixFailed);
            this.m_rankPrefixLoader.removeEventListener(SecurityErrorEvent.SECURITY_ERROR,this.handleRankPrefixFailed);
            try { this.m_rankPrefixLoader.close(); } catch(error:Error) { }
            this.m_rankPrefixLoader = null;
         }
      }

      final private function handleRankPrefixLoaded(param1:Event) : void
      {
         if(param1.target != this.m_rankPrefixLoader)
         {
            return;
         }
         var _loc2_:String = String(this.m_rankPrefixLoader.data);
         clearTimeout(this.m_rankPrefixRetry);
         this.cancelRankPrefixLoad();
         if(_loc2_ == "!" && this.m_rankPrefixAttempts < 20)
         {
            ++this.m_rankPrefixAttempts;
            this.m_rankPrefixRetry = setTimeout(this.loadRankPrefix,1000,this.m_rankPrefixName);
            return;
         }
         this.m_rankPrefix = _loc2_ == "!" ? "" : _loc2_;
         if(this.m_playerData && this.m_playerData.PlayerName == this.m_rankPrefixName)
         {
            this.setPlayerName(this.m_playerData.PlayerName);
         }
         this.m_rankPrefixRetry = setTimeout(this.loadRankPrefix,5000,this.m_rankPrefixName);
      }

      final private function handleRankPrefixFailed(param1:Event) : void
      {
         if(param1 && param1.target != this.m_rankPrefixLoader) return;
         clearTimeout(this.m_rankPrefixRetry);
         this.cancelRankPrefixLoad();
         this.m_rankPrefix = "";
         if(this.m_playerData) this.setPlayerName(this.m_playerData.PlayerName);
         if(param1)
         {
            this.m_rankPrefix = "[" + param1.toString() + "] ";
            this.setPlayerName(this.m_playerData.PlayerName);
         }
         this.m_rankPrefixRetry = setTimeout(this.loadRankPrefix,5000,this.m_rankPrefixName);
      }
      
      final private function setPlayerTitle(param1:String) : void
      {
         if(this.xpRankTextField == null)
         {
            return;
         }
         var _loc2_:Boolean = this.xpRankTextField.visible;
         if(param1.length > 0)
         {
            this.xpRankTextField.text = param1.toUpperCase();
            this.xpRankTextField.visible = true;
            if(this.m_playerData)
            {
               PlayerTitleStyleManager.getInstance().applyTitleStyle(this.xpRankTextField,this.m_playerData.TitleColor,this.m_playerData.TitleGlowColor);
               TextFieldEx.setTextAutoSize(this.xpRankTextField,TextFieldEx.TEXTAUTOSZ_SHRINK);
            }
         }
         else
         {
            this.xpRankTextField.text = "";
            this.xpRankTextField.visible = false;
         }
         if(_loc2_ != this.xpRankTextField.visible)
         {
            if(this.playerNameTextField)
            {
               TextFieldEx.setVerticalAlign(this.playerNameTextField,this.xpRankTextField.visible ? TextFieldEx.VALIGN_BOTTOM : TextFieldEx.VALIGN_CENTER);
            }
            this.reflowUI();
         }
      }
      
      final private function setLocalPlayer(param1:Boolean) : void
      {
         if(param1 == this.m_isLocalPlayer)
         {
            return;
         }
         this.m_isLocalPlayer = param1;
         this.validateTextColor();
      }
      
      final private function setTextField(param1:TextField, param2:*) : void
      {
         param1.text = String(param2);
      }
      
      final private function setDisconnected(param1:Boolean) : void
      {
         if(param1 == this.m_disconnected)
         {
            return;
         }
         this.m_disconnected = param1;
         TweenMax.killTweensOf(this,false,{"alpha":true});
         TweenMax.to(this,0.2,{"alpha":(this.m_disconnected ? 0.4 : 1)});
         this.pingLabel.visible = !param1;
      }
      
      final private function beginMvpAnimation(param1:TimerEvent) : void
      {
         this.m_mvpTimer.stop();
         if(this.mvpIcon)
         {
            this.mvpIcon.visible = true;
            this.mvpIcon.gotoAndPlay(1);
            EndRoundSounds.playSound(EndRoundSounds.SLAMIN_MVP);
         }
      }
      
      final private function validateTextColor() : void
      {
         var _loc2_:TextField = null;
         var _loc3_:TextFormat = null;
         var _loc1_:uint = this.m_teamStyle == null || this.m_isLocalPlayer ? 16777215 : ColorUtils.multiplyColor(this.m_teamStyle.colorTransform.color,2,80);
         this.playerNameTextField.textColor = _loc1_;
         for each(_loc2_ in this.m_statsTextFields)
         {
            _loc2_.textColor = _loc1_;
         }
         if(this.m_clubTag)
         {
            _loc3_ = this.playerNameTextField.getTextFormat();
            _loc3_.color = ClubsManager.PLAYER_TAG_COLOR;
            this.playerNameTextField.setTextFormat(_loc3_,0,this.m_clubTag.length + 2);
         }
      }
      
      final private function setSkillIcon(param1:int) : void
      {
         this.m_skillTier = param1;
         if(TAGameShellInstance.get().checkCanShowRankInfo())
         {
            this.rankIcon.oldSkillIcon.visible = this.rankIcon.newSkillIcon.visible = true;
            this.rankIcon.oldSkillIcon.gotoAndStop(Rankings.getRankFrameNameByTier(this.m_skillTier));
         }
         else
         {
            this.rankIcon.oldSkillIcon.visible = this.rankIcon.newSkillIcon.visible = false;
         }
         this.reflowUI();
      }
      
      final private function showRankChange(param1:int, param2:int) : void
      {
         if(param2 > param1)
         {
            this.rankIcon.rankUp();
         }
         else
         {
            this.rankIcon.rankDown();
         }
      }
      
      final private function reflowUI() : void
      {
         this.playerAvatar.x = this.m_initAvatarPosX + (this.rankIcon.oldSkillIcon.visible ? this.s_skillIconBuffer : 0);
         this.partyUpIcon.x = this.partyIcon.x = this.playerAvatar.x + this.s_skillIconBuffer + 11;
         this.playerNameTextField.x = this.xpRankTextField.x = this.partyIcon.x + (this.partyIcon.visible || this.partyUpIcon.visible ? this.s_partyIconBuffer - 8 : 0);
         this.playerNameTextField.y = this.xpRankTextField.text != "" ? this.m_initPlayerNamPosY : Number(this.stat1TextField.y);
         this.partyUpIcon.y = this.speakingIcon.y = this.playerNameTextField.y + 1;
         this.playerNameTextField.width = this.xpRankTextField.width = this.mvpIcon.x - this.playerNameTextField.x - 15;
         this.speakingIcon.x = Math.max(this.xpRankTextField.x + (this.xpRankTextField.textWidth < this.xpRankTextField.width ? this.xpRankTextField.textWidth : this.xpRankTextField.width),this.playerNameTextField.x + (this.playerNameTextField.textWidth < this.playerNameTextField.width ? this.playerNameTextField.textWidth : this.playerNameTextField.width));
      }
      
      public function updatePlayerSkill(param1:Object) : void
      {
         var _loc3_:Boolean = false;
         var _loc2_:int = Boolean(param1) && Boolean(param1["tier"]) && param1["tier"] >= 0 ? int(param1["tier"]) : this.m_skillTier;
         this.rankIcon.oldSkillIcon.gotoAndStop(Rankings.getRankFrameNameByTier(_loc2_));
         this.rankIcon.newSkillIcon.gotoAndStop(Rankings.getRankFrameNameByTier(this.m_skillTier));
         if(param1)
         {
            _loc3_ = this.m_isLocalPlayer && _loc2_ != this.m_skillTier;
            if(_loc3_)
            {
               clearTimeout(this.m_rankChangeAnimTimeout);
               this.m_rankChangeAnimTimeout = setTimeout(this.showRankChange,this.m_rankChangeTime,_loc2_,this.m_skillTier);
            }
         }
      }
      
      final private function handleTeamChanged(param1:Event) : void
      {
         this.dispatchEvent(param1);
      }
   }
}

