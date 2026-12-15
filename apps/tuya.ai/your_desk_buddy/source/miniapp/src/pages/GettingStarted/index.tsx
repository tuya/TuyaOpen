import React from 'react';
import { ScrollView, Text, View, router, setClipboardData, showToast } from '@ray-js/ray';
import { Button, NavBar } from '@ray-js/smart-ui';
import Strings from '@/i18n';
import styles from './index.module.less';

const steps = [
  {
    number: 'guideStepConnectNumber',
    title: 'guideStepConnectTitle',
    body: 'guideStepConnectBody',
  },
  { number: 'guideStepRoleNumber', title: 'guideStepRoleTitle', body: 'guideStepRoleBody' },
  { number: 'guideStepVoiceNumber', title: 'guideStepVoiceTitle', body: 'guideStepVoiceBody' },
  { number: 'guideStepTalkNumber', title: 'guideStepTalkTitle', body: 'guideStepTalkBody' },
  {
    number: 'guideStepHistoryNumber',
    title: 'guideStepHistoryTitle',
    body: 'guideStepHistoryBody',
  },
] as const;

const resources = [
  {
    title: 'guideGd32Title',
    body: 'guideGd32Body',
    links: [{ label: 'guideGd32ToolsLabel', address: 'guideGd32ToolsUrl' }],
  },
  {
    title: 'guideTuyaOpenTitle',
    body: 'guideTuyaOpenBody',
    links: [
      { label: 'guideTuyaOpenSiteLabel', address: 'guideTuyaOpenSiteUrl' },
      { label: 'guideTuyaOpenSourceLabel', address: 'guideTuyaOpenSourceUrl' },
    ],
  },
] as const;

const goBack = () => router.back();

const showCopyFailure = () => {
  showToast({ title: Strings.getLang('guideCopyFailure'), icon: 'none' });
};

const copyAddress = (address: string) => {
  try {
    setClipboardData({
      data: address,
      success: () => {
        showToast({ title: Strings.getLang('guideCopySuccess'), icon: 'none' });
      },
      fail: showCopyFailure,
    });
  } catch {
    showCopyFailure();
  }
};

export default function GettingStarted() {
  return (
    <View className={styles.page}>
      <NavBar
        title={Strings.getLang('guidePageTitle')}
        leftArrow
        leftText={Strings.getLang('guideBack')}
        onClickLeft={goBack}
        border={false}
        customClass={styles.navBar}
      />
      <ScrollView scrollY className={styles.scroll}>
        <View className={styles.content}>
          <View className={styles.hero}>
            <Text className={styles.eyebrow}>{Strings.getLang('guideBrand')}</Text>
            <Text className={styles.heroTitle}>{Strings.getLang('guideHeroTitle')}</Text>
            <Text className={styles.heroBody}>{Strings.getLang('guideHeroBody')}</Text>
          </View>

          <Text className={styles.sectionTitle}>{Strings.getLang('guideStepsTitle')}</Text>
          <View className={styles.steps}>
            {steps.map(step => (
              <View className={styles.step} key={step.title}>
                <Text className={styles.stepNumber}>{Strings.getLang(step.number)}</Text>
                <View className={styles.stepContent}>
                  <Text className={styles.stepTitle}>{Strings.getLang(step.title)}</Text>
                  <Text className={styles.body}>{Strings.getLang(step.body)}</Text>
                </View>
              </View>
            ))}
          </View>

          <View className={styles.note}>
            <Text className={styles.noteTitle}>{Strings.getLang('guideDeviceNoteTitle')}</Text>
            <Text className={styles.body}>{Strings.getLang('guideDeviceNoteBody')}</Text>
          </View>

          <View className={styles.developerHeading}>
            <Text className={styles.sectionTitle}>{Strings.getLang('guideDeveloperTitle')}</Text>
            <Text className={styles.body}>{Strings.getLang('guideDeveloperBody')}</Text>
          </View>
          {resources.map(resource => (
            <View className={styles.resourceCard} key={resource.title}>
              <Text className={styles.resourceTitle}>{Strings.getLang(resource.title)}</Text>
              <Text className={styles.body}>{Strings.getLang(resource.body)}</Text>
              {resource.links.map(link => (
                <View className={styles.resourceLink} key={link.address}>
                  <Text className={styles.linkLabel}>{Strings.getLang(link.label)}</Text>
                  <Text className={styles.address}>{Strings.getLang(link.address)}</Text>
                  <Button
                    plain
                    size="small"
                    color="var(--gd-primary, #0068B7)"
                    customClass={styles.copyButton}
                    onClick={() => copyAddress(Strings.getLang(link.address))}
                  >
                    {Strings.getLang('guideCopyAddress')}
                  </Button>
                </View>
              ))}
            </View>
          ))}
          <View className={styles.footer}>
            <Button
              block
              color="var(--gd-primary, #0068B7)"
              customClass={styles.backButton}
              onClick={goBack}
            >
              {Strings.getLang('guideBackToPanel')}
            </Button>
          </View>
        </View>
      </ScrollView>
    </View>
  );
}
